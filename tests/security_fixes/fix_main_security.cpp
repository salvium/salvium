#include "gtest/gtest.h"

#include "cryptonote_basic/account.h"
#include "cryptonote_basic/connection_context.h"
#include "cryptonote_basic/cryptonote_basic_impl.h"
#include "cryptonote_config.h"
#include "cryptonote_core/cryptonote_core.h"
#include "cryptonote_core/cryptonote_tx_utils.h"
#include "cryptonote_core/tx_rules_engine.h"
#include "crypto/crypto.h"
#include "crypto/generators.h"
#include "device/device.hpp"
#include "hardforks/hardforks.h"
#include "ringct/bulletproofs_plus.h"
#include "ringct/rctSigs.h"
#include "wallet/tx_builder.h"
#include "wallet/wallet2.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace tools::wallet
{
bool get_address_openings_x_y(
  const cryptonote::transaction& tx,
  const cryptonote::tx_source_entry& src,
  const wallet2& wallet,
  crypto::secret_key& x_out,
  crypto::secret_key& y_out);
}

class wallet_accessor_test
{
public:
  static void set_transfers(tools::wallet2& wallet,
      tools::wallet2::transfer_container transfers)
  {
    wallet.m_transfers = std::move(transfers);
    wallet.m_transfers_indices.clear();
    for (size_t i = 0; i < wallet.m_transfers.size(); ++i)
      wallet.m_transfers_indices[wallet.m_transfers[i].asset_type].insert(i);
  }

  static void rebuild_locked_coins(tools::wallet2& wallet)
  {
    wallet.rebuild_locked_coins();
  }
};

namespace
{
rct::rctSig make_native_signature(const bool carrot, const bool valid_spend_authority = true)
{
  rct::rctSig value;
  value.type = carrot ? rct::RCTTypeSalviumOne : rct::RCTTypeSalviumZero;
  value.message = rct::skGen();
  value.txnFee = 1;
  value.salvium_data.salvium_data_type = carrot ? rct::SalviumOne : rct::SalviumZero;

  const rct::key x = rct::skGen();
  const rct::key y = rct::skGen();
  const rct::key mask = rct::skGen();
  const rct::key pseudo_mask = rct::skGen();
  rct::ctkey real;
  if (carrot)
    rct::addKeys2(real.dest, x, y, rct::pk2rct(crypto::get_T()));
  else
    real.dest = rct::scalarmultBase(x);
  real.mask = rct::commit(100, mask);

  rct::ctkeyV ring;
  for (unsigned i = 0; i < 16; ++i)
    ring.push_back({rct::pkGen(), rct::pkGen()});
  ring[7] = real;
  value.mixRing = {ring};

  const rct::keyV output_masks{rct::skGen(), rct::skGen()};
  value.p.bulletproofs_plus = {
    rct::bulletproof_plus_PROVE(std::vector<uint64_t>{50, 49}, output_masks)
  };
  value.ecdhInfo.resize(2);

  const rct::key change_x = rct::skGen();
  const rct::key change_y = rct::skGen();
  rct::key change;
  rct::addKeys2(change, change_x, change_y, rct::pk2rct(crypto::get_T()));
  value.outPk = {
    {rct::pkGen(), rct::commit(50, output_masks[0])},
    {change, rct::commit(49, output_masks[1])}
  };
  value.p.pseudoOuts = {rct::commit(100, pseudo_mask)};

  rct::key sum;
  rct::key difference;
  sc_add(sum.bytes, output_masks[0].bytes, output_masks[1].bytes);
  sc_sub(difference.bytes, pseudo_mask.bytes, sum.bytes);
  value.p_r = rct::scalarmultBase(difference);
  value.salvium_data.pr_proof = rct::PRProof_Gen(difference);
  if (carrot && valid_spend_authority)
    value.salvium_data.sa_proof = rct::SAProof_Gen(change, change_x, change_y);

  auto& device = hw::get_device("default");
  const auto message = rct::get_pre_mlsag_hash(value, device);
  if (carrot)
    value.p.TCLSAGs = {
      rct::proveRctTCLSAGSimple(message, ring, x, y, mask, pseudo_mask,
        value.p.pseudoOuts[0], 7, device)
    };
  else
    value.p.CLSAGs = {
      rct::proveRctCLSAGSimple(message, ring, {x, mask}, pseudo_mask,
        value.p.pseudoOuts[0], 7, device)
    };
  return value;
}

tools::wallet2::transfer_details make_stake_balance_output(
    const uint64_t amount, const cryptonote::transaction_type type,
    const uint32_t account)
{
  tools::wallet2::transfer_details output{};
  output.m_block_height = 1;
  output.m_tx.version = 2;
  output.m_tx.type = type;
  output.m_tx.source_asset_type = "SAL1";
  output.m_tx.destination_asset_type = "SAL1";
  output.m_txid = crypto::rand<crypto::hash>();
  output.m_internal_output_index = 0;
  output.m_td_origin_idx = std::numeric_limits<uint64_t>::max();
  output.m_amount = amount;
  output.m_rct = true;
  output.m_subaddr_index = {account, 0};
  output.asset_type = "SAL1";
  cryptonote::txout_to_carrot_v1 target{};
  target.key = rct::rct2pk(rct::pkGen());
  target.asset_type = "SAL1";
  output.m_tx.vout.push_back(cryptonote::tx_out{amount, target});
  return output;
}
}

TEST(fix_main_security, expected_hash_bounds)
{
  cryptonote::cryptonote_connection_context context;
  context.m_expected_heights_start = 100;
  context.m_expected_heights = {crypto::rand<crypto::hash>(), crypto::rand<crypto::hash>()};
  EXPECT_FALSE(context.get_expected_hash(99));
  ASSERT_TRUE(context.get_expected_hash(100));
  EXPECT_EQ(context.m_expected_heights[0], *context.get_expected_hash(100));
  ASSERT_TRUE(context.get_expected_hash(101));
  EXPECT_EQ(context.m_expected_heights[1], *context.get_expected_hash(101));
  EXPECT_FALSE(context.get_expected_hash(102));
  context.m_expected_heights.clear();
  EXPECT_FALSE(context.get_expected_hash(100));
}

TEST(fix_main_security, empty_tree_hash_is_null)
{
  crypto::hash root;
  memset(root.data, 0xff, sizeof(root.data));
  crypto::tree_hash(nullptr, 0, root.data);
  EXPECT_EQ(root, crypto::null_hash);
}

TEST(fix_main_security, hf14_schedule_preserves_reward_allotment)
{
  EXPECT_EQ(uint64_t{643000}, HF14_MAINNET_HEIGHT);
  ASSERT_GT(num_mainnet_hard_forks, 0u);
  const hardfork_t& fork = mainnet_hard_forks[num_mainnet_hard_forks - 1];
  EXPECT_EQ(HF_VERSION_AUDIT_RECONCILIATION, fork.version);
  EXPECT_EQ(HF14_MAINNET_HEIGHT, fork.height);
  EXPECT_EQ(0u, fork.threshold);

  cryptonote::account_base miner;
  miner.generate();
  cryptonote::transaction tx;
  crypto::public_key reward_key{};
  ASSERT_TRUE(cryptonote::construct_miner_tx(
    HF14_MAINNET_HEIGHT, 300000, PREMINE_AMOUNT, 1000, 123456789,
    miner.get_keys().m_account_address, reward_key, tx, cryptonote::MAINNET,
    {}, {}, 999, HF_VERSION_AUDIT_RECONCILIATION));
  ASSERT_EQ(2u, tx.vout.size());
  uint64_t ordinary_output_total = 0;
  std::vector<uint64_t> output_amounts;
  for (const auto& output : tx.vout)
  {
    const auto* target = boost::get<cryptonote::txout_to_carrot_v1>(&output.target);
    ASSERT_NE(nullptr, target);
    EXPECT_EQ("SAL1", target->asset_type);
    ordinary_output_total += output.amount;
    output_amounts.push_back(output.amount);
  }

  const uint64_t total_reward = ordinary_output_total + tx.amount_burnt;
  const uint64_t expected_treasury = total_reward * BLOCK_REWARD_TREASURY_PCT / 100;
  const uint64_t expected_stake =
    (total_reward - expected_treasury) * BLOCK_REWARD_STAKER_PCT / 100;
  const uint64_t expected_miner = total_reward - expected_treasury - expected_stake;
  EXPECT_EQ(expected_stake, tx.amount_burnt);

  std::sort(output_amounts.begin(), output_amounts.end());
  std::vector<uint64_t> expected_outputs{expected_miner, expected_treasury};
  std::sort(expected_outputs.begin(), expected_outputs.end());
  EXPECT_EQ(expected_outputs, output_amounts);

  cryptonote::address_parse_info treasury_address;
  ASSERT_TRUE(cryptonote::get_account_address_from_str(treasury_address, cryptonote::MAINNET,
    ::config::TREASURY_ADDRESS_CARROT_HF14));
  carrot::CarrotDestinationV1 treasury_destination;
  carrot::make_carrot_main_address_v1(treasury_address.address.m_spend_public_key,
    treasury_address.address.m_view_public_key, treasury_destination);
  const carrot::CarrotPaymentProposalV1 treasury_proposal{
    .destination = treasury_destination,
    .amount = expected_treasury,
    .asset_type = "SAL1",
    .randomness = cryptonote::get_deterministic_treasury_anchor_from_height(HF14_MAINNET_HEIGHT)
  };
  carrot::CarrotCoinbaseEnoteV1 expected_treasury_enote;
  carrot::get_coinbase_output_proposal_v1(
    treasury_proposal, HF14_MAINNET_HEIGHT, expected_treasury_enote);

  bool found_new_treasury_allotment = false;
  for (const auto& output : tx.vout)
  {
    const auto& target = boost::get<cryptonote::txout_to_carrot_v1>(output.target);
    if (output.amount == expected_treasury && target.key == expected_treasury_enote.onetime_address)
      found_new_treasury_allotment = true;
  }
  EXPECT_TRUE(found_new_treasury_allotment);

  const auto& hf14_rules = cryptonote::txrules::rules_for_hf(HF_VERSION_AUDIT_RECONCILIATION);
  EXPECT_EQ(HF_VERSION_AUDIT_RECONCILIATION, hf14_rules.hf_version);
  EXPECT_FALSE(hf14_rules.shutdown_user_txs);
  EXPECT_NE(hf14_rules.by_type.end(), hf14_rules.by_type.find(cryptonote::STAKE));
}

TEST(fix_main_security, hf14_treasury_address_activation)
{
  EXPECT_EQ(::config::TREASURY_ADDRESS_CARROT,
    cryptonote::get_treasury_address_carrot(cryptonote::MAINNET, HF14_MAINNET_HEIGHT - 1));
  EXPECT_EQ(::config::TREASURY_ADDRESS_CARROT_HF14,
    cryptonote::get_treasury_address_carrot(cryptonote::MAINNET, HF14_MAINNET_HEIGHT));

  cryptonote::address_parse_info address_info;
  ASSERT_TRUE(cryptonote::get_account_address_from_str(address_info, cryptonote::MAINNET,
    cryptonote::get_treasury_address_carrot(cryptonote::MAINNET, HF14_MAINNET_HEIGHT)));
  EXPECT_FALSE(address_info.is_subaddress);
  EXPECT_FALSE(address_info.has_payment_id);
  EXPECT_TRUE(address_info.is_carrot);
}

TEST(fix_main_security, encrypted_view_key_rejects_malformed_payloads)
{
  crypto::public_key public_key;
  crypto::secret_key secret_key;
  crypto::generate_keys(public_key, secret_key);
  crypto::public_key input_public_key;
  crypto::secret_key input;
  crypto::generate_keys(input_public_key, input);
  crypto::secret_key output{};
  const std::string encrypted = cryptonote::encrypt_pvk(input, public_key);
  ASSERT_TRUE(cryptonote::decrypt_pvk(encrypted, secret_key, output));
  EXPECT_EQ(input, output);
  EXPECT_FALSE(cryptonote::decrypt_pvk("", secret_key, output));
  EXPECT_FALSE(cryptonote::decrypt_pvk(encrypted + "00", secret_key, output));
  EXPECT_FALSE(cryptonote::decrypt_pvk(encrypted.substr(1), secret_key, output));
  std::string non_hex = encrypted;
  non_hex[0] = 'z';
  EXPECT_FALSE(cryptonote::decrypt_pvk(non_hex, secret_key, output));
}

TEST(fix_main_security, wallet_construction_bounds)
{
  tools::wallet2 wallet;
  cryptonote::transaction tx;
  cryptonote::tx_source_entry source{};
  crypto::secret_key x;
  crypto::secret_key y;
  EXPECT_ANY_THROW(tools::wallet::get_address_openings_x_y(tx, source, wallet, x, y));
  EXPECT_ANY_THROW(tools::wallet::make_carrot_transaction_proposals_wallet2_transfer(
    wallet, {}, 1, 1, {}, cryptonote::transaction_type::TRANSFER, 0, {}, {}, 0));
}

TEST(fix_main_security, matured_stake_rebuild_removes_stale_principal)
{
  constexpr uint32_t account = 1;
  auto stake = make_stake_balance_output(
    5 * COIN, cryptonote::transaction_type::STAKE, account);
  stake.m_tx.amount_burnt = 15 * COIN;

  tools::wallet2 wallet;
  wallet_accessor_test::set_transfers(wallet, {stake});
  wallet_accessor_test::rebuild_locked_coins(wallet);
  ASSERT_EQ(20 * COIN, wallet.balance(account, "SAL1", false));

  auto payout = make_stake_balance_output(
    16 * COIN, cryptonote::transaction_type::PROTOCOL, account);
  payout.m_td_origin_idx = 0;
  wallet_accessor_test::set_transfers(wallet, {stake, payout});

  ASSERT_EQ(36 * COIN, wallet.balance(account, "SAL1", false));
  wallet_accessor_test::rebuild_locked_coins(wallet);
  EXPECT_EQ(21 * COIN, wallet.balance(account, "SAL1", false));
}

TEST(fix_main_security, native_ringct_dimensions_and_spend_authority)
{
  for (const bool carrot : {false, true})
  {
    const auto valid = make_native_signature(carrot);
    const auto tx_type = carrot
      ? cryptonote::transaction_type::TRANSFER
      : cryptonote::transaction_type::UNSET;
    ASSERT_TRUE(rct::verRctSemanticsSimple(valid));
    ASSERT_TRUE(rct::verRctNonSemanticsSimple(valid, tx_type, carrot));

    auto invalid_difference_commitment = valid;
    invalid_difference_commitment.p_r = rct::pkGen();
    EXPECT_FALSE(rct::verRctSemanticsSimple(invalid_difference_commitment))
      << "carrot " << carrot;

    for (unsigned mutation = 0; mutation < 12; ++mutation)
    {
      auto invalid = valid;
      switch (mutation)
      {
        case 0: invalid.p.TCLSAGs.clear(); invalid.p.CLSAGs.clear(); break;
        case 1:
          if (carrot) invalid.p.TCLSAGs.push_back(invalid.p.TCLSAGs.front());
          else invalid.p.CLSAGs.push_back(invalid.p.CLSAGs.front());
          break;
        case 2: invalid.p.MGs.resize(1); break;
        case 3:
          if (carrot) invalid.p.CLSAGs.resize(1);
          else invalid.p.TCLSAGs.resize(1);
          break;
        case 4: invalid.mixRing.clear(); break;
        case 5: invalid.mixRing.push_back(invalid.mixRing.front()); break;
        case 6: invalid.p.pseudoOuts.clear(); break;
        case 7: invalid.p.pseudoOuts.push_back(invalid.p.pseudoOuts.front()); break;
        case 8: invalid.outPk.pop_back(); break;
        case 9: invalid.ecdhInfo.pop_back(); break;
        case 10: invalid.outPk.push_back(invalid.outPk.front()); break;
        case 11: invalid.ecdhInfo.push_back(invalid.ecdhInfo.front()); break;
      }
      EXPECT_FALSE(rct::verRctNonSemanticsSimple(invalid, tx_type, carrot))
        << "carrot " << carrot << ", mutation " << mutation;
    }

    if (carrot)
    {
      const auto missing_authority = make_native_signature(true, false);
      EXPECT_TRUE(rct::verRctNonSemanticsSimple(
        missing_authority, cryptonote::transaction_type::TRANSFER, false));
      EXPECT_FALSE(rct::verRctNonSemanticsSimple(
        missing_authority, cryptonote::transaction_type::TRANSFER, true));
    }
  }
}

namespace
{
bool known_security_test_asset(const void*, const std::string& asset_type)
{
  return asset_type == "salYAHU";
}

cryptonote::transaction make_asset_flow_test_transaction(
    const std::string& source_asset, const std::string& destination_asset,
    const std::string& output_asset)
{
  cryptonote::transaction tx;
  tx.version = TRANSACTION_VERSION_ENABLE_TOKENS;
  tx.type = cryptonote::transaction_type::TRANSFER;
  tx.source_asset_type = source_asset;
  tx.destination_asset_type = destination_asset;
  tx.rct_signatures.type = rct::RCTTypeSalviumOne;

  cryptonote::txin_to_key input;
  input.asset_type = source_asset;
  tx.vin.emplace_back(std::move(input));

  for (unsigned i = 0; i < 2; ++i)
  {
    cryptonote::txout_to_carrot_v1 target;
    target.key = rct::rct2pk(rct::pkGen());
    target.asset_type = output_asset;
    tx.vout.push_back(cryptonote::tx_out{0, target});
  }
  tx.rct_signatures.ecdhInfo.resize(tx.vout.size());
  tx.rct_signatures.outPk.resize(tx.vout.size());
  return tx;
}
}

TEST(fix_main_security, hf14_rejects_cross_asset_output_minting)
{
  cryptonote::txrules::validation_env env;
  env.hf = HF_VERSION_AUDIT_RECONCILIATION;
  env.height = HF14_MAINNET_HEIGHT;
  env.mode = cryptonote::txrules::validation_mode::block;
  env.nettype = cryptonote::MAINNET;
  env.token_state.asset_exists = &known_security_test_asset;

  const auto& rules = cryptonote::txrules::rules_for_hf(env.hf);
  std::string reason;

  auto token_to_native = make_asset_flow_test_transaction("salYAHU", "salYAHU", "SAL1");
  auto context = cryptonote::txrules::analyze_tx(token_to_native, env);
  EXPECT_FALSE(cryptonote::txrules::validate_tx_against_rules(
      token_to_native, context, rules, env, &reason));

  auto native_to_token = make_asset_flow_test_transaction("SAL1", "SAL1", "salYAHU");
  context = cryptonote::txrules::analyze_tx(native_to_token, env);
  EXPECT_FALSE(cryptonote::txrules::validate_tx_against_rules(
      native_to_token, context, rules, env, &reason));

  auto valid_token_transfer = make_asset_flow_test_transaction("salYAHU", "salYAHU", "salYAHU");
  context = cryptonote::txrules::analyze_tx(valid_token_transfer, env);
  EXPECT_TRUE(cryptonote::txrules::validate_tx_against_rules(
      valid_token_transfer, context, rules, env, &reason)) << reason;
}

TEST(fix_main_security, block_reverifies_pooled_transaction_semantics)
{
  using cryptonote::relay_method;
  EXPECT_TRUE(cryptonote::should_verify_incoming_tx_semantics(relay_method::fluff, false, false));
  EXPECT_FALSE(cryptonote::should_verify_incoming_tx_semantics(relay_method::fluff, true, false));
  EXPECT_TRUE(cryptonote::should_verify_incoming_tx_semantics(relay_method::block, true, false));
  EXPECT_FALSE(cryptonote::should_verify_incoming_tx_semantics(relay_method::block, true, true));
}

int main(int argc, char** argv)
{
  testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
