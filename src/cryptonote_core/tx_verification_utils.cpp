// Copyright (c) 2023, The Monero Project
//
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without modification, are
// permitted provided that the following conditions are met:
//
// 1. Redistributions of source code must retain the above copyright notice, this list of
//    conditions and the following disclaimer.
//
// 2. Redistributions in binary form must reproduce the above copyright notice, this list
//    of conditions and the following disclaimer in the documentation and/or other
//    materials provided with the distribution.
//
// 3. Neither the name of the copyright holder nor the names of its contributors may be
//    used to endorse or promote products derived from this software without specific
//    prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY
// EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
// MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL
// THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
// PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT,
// STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF
// THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

#include <boost/iterator/transform_iterator.hpp>
#include <sstream>

#include "cryptonote_basic/cryptonote_format_utils.h"
#include "cryptonote_core/blockchain.h"
#include "cryptonote_core/tx_verification_utils.h"
#include "ringct/rctSigs.h"

#undef MONERO_DEFAULT_LOG_CATEGORY
#define MONERO_DEFAULT_LOG_CATEGORY "blockchain"

// VER_ASSERT macro removed (T3-4): converted all usages to if/MERROR/return-false

using namespace cryptonote;

// Do RCT expansion, then do post-expansion sanity checks, then do full non-semantics verification.
static bool expand_tx_and_ver_rct_non_sem(transaction& tx, const rct::ctkeyM& mix_ring, uint8_t hf_version)
{
    // Pruned transactions can not be expanded and verified because they are missing RCT data
    if (tx.pruned) { MERROR("Pruned transaction will not pass verRctNonSemanticsSimple"); return false; }

    // Calculate prefix hash
    const crypto::hash tx_prefix_hash = get_transaction_prefix_hash(tx);

    // Expand mixring, tx inputs, tx key images, prefix hash message, etc into the RCT sig
    const bool exp_res = Blockchain::expand_transaction_2(tx, tx_prefix_hash, mix_ring, hf_version);
    if (!exp_res) { MERROR("Failed to expand rct signatures!"); return false; }

    const rct::rctSig& rv = tx.rct_signatures;

    // Check that expanded RCT mixring == input mixring
    if (rv.mixRing != mix_ring) { MERROR("Failed to check ringct signatures: mismatched pubkeys/mixRing"); return false; }

    // Check CLSAG/MLSAG size against transaction input
    const size_t n_sigs = rct::is_rct_tclsag(rv.type) ? rv.p.TCLSAGs.size() : 
    (
        rct::is_rct_clsag(rv.type) ? rv.p.CLSAGs.size() : rv.p.MGs.size()
    );
    if (n_sigs != tx.vin.size()) { MERROR("Failed to check ringct signatures: mismatched input sigs/vin sizes"); return false; }

    // For each input, check that the key images were copied into the expanded RCT sig correctly
    for (size_t n = 0; n < n_sigs; ++n)
    {
        const crypto::key_image& nth_vin_image = boost::get<txin_to_key>(tx.vin[n]).k_image;

        if (rct::is_rct_tclsag(rv.type))
        {
            const bool ki_match = 0 == memcmp(&nth_vin_image, &rv.p.TCLSAGs[n].I, 32);
            if (!ki_match) { MERROR("Failed to check ringct signatures: mismatched TCLSAG key image"); return false; }
        }
        else if (rct::is_rct_clsag(rv.type))
        {
            const bool ki_match = 0 == memcmp(&nth_vin_image, &rv.p.CLSAGs[n].I, 32);
            if (!ki_match) { MERROR("Failed to check ringct signatures: mismatched CLSAG key image"); return false; }
        }
        else
        {
            const bool mg_nonempty = !rv.p.MGs[n].II.empty();
            if (!mg_nonempty) { MERROR("Failed to check ringct signatures: missing MLSAG key image"); return false; }
            const bool ki_match = 0 == memcmp(&nth_vin_image, &rv.p.MGs[n].II[0], 32);
            if (!ki_match) { MERROR("Failed to check ringct signatures: mismatched MLSAG key image"); return false; }
        }
    }

    // Mix ring data is now known to be correctly incorporated into the RCT sig inside tx.
    const bool enforce_spend_authority = hf_version >= HF_VERSION_AUDIT_RECONCILIATION;
    return rct::verRctNonSemanticsSimple(rv, tx.type, enforce_spend_authority);
}

// Create a unique identifier for pair of tx blob + mix ring
static crypto::hash calc_tx_mixring_hash(const transaction& tx, const rct::ctkeyM& mix_ring,
    const bool enforce_spend_authority)
{
    std::stringstream ss;

    // Start with domain seperation
    ss << config::HASH_KEY_TXHASH_AND_MIXRING;

    // Then add TX hash
    const crypto::hash tx_hash = get_transaction_hash(tx);
    ss.write(tx_hash.data, sizeof(crypto::hash));

    // A pre-fork cache success must never satisfy post-fork verification.
    ss.put(enforce_spend_authority ? '\1' : '\0');

    // Then serialize mix ring
    binary_archive<true> ar(ss);
    ::do_serialize(ar, const_cast<rct::ctkeyM&>(mix_ring));

    // Calculate hash of TX hash and mix ring blob
    crypto::hash tx_and_mixring_hash;
    get_blob_hash(ss.str(), tx_and_mixring_hash);

    return tx_and_mixring_hash;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

namespace cryptonote
{

bool collect_points_for_torsion_check(const transaction& tx,
    std::vector<rct::key> &pubkeys_and_commitments_inout)
{
    for (std::size_t i = 0; i < tx.vout.size(); ++i)
    {
        // Don't need to collect points if we're not checking the tx outs for torsion
        if (!cryptonote::output_checked_for_torsion(tx.vout[i].target))
            continue;

        crypto::public_key output_pubkey;
        if (!cryptonote::get_output_public_key(tx.vout[i], output_pubkey))
            return false;
        rct::key pubkey = rct::pk2rct(output_pubkey);

        rct::key commitment;
        if (!rct::getCommitment(tx, i, commitment))
            return false;

        pubkeys_and_commitments_inout.emplace_back(pubkey);
        pubkeys_and_commitments_inout.emplace_back(commitment);
    }

    return true;
}



bool collect_pubkeys_and_commitments(const transaction& tx, std::vector<rct::key> &pubkeys_and_commitments_inout)
{
    for (std::size_t i = 0; i < tx.vout.size(); ++i)
    {
        crypto::public_key output_pubkey;
        if (!cryptonote::get_output_public_key(tx.vout[i], output_pubkey))
            return false;
        rct::key pubkey = rct::pk2rct(output_pubkey);

        rct::key commitment;
        if (!rct::getCommitment(tx, i, commitment))
            return false;

        pubkeys_and_commitments_inout.emplace_back(pubkey);
        pubkeys_and_commitments_inout.emplace_back(commitment);
    }

    return true;
}

uint64_t get_transaction_weight_limit(const uint8_t hf_version)
{
    // from v2, limit a tx to 50% of the minimum block weight
    if (hf_version >= 2)
        return get_min_block_weight(hf_version) / 2 - CRYPTONOTE_COINBASE_BLOB_RESERVED_SIZE;
    else
        return get_min_block_weight(hf_version) - CRYPTONOTE_COINBASE_BLOB_RESERVED_SIZE;
}

bool are_transaction_output_pubkeys_sorted(const transaction_prefix &tx_prefix)
{
    crypto::public_key last_output_pubkey = crypto::null_pkey;
    for (const tx_out &o : tx_prefix.vout) {
      crypto::public_key output_pubkey;
      if (!get_output_public_key(o, output_pubkey)) {
        return false;
      }
      else if (!(output_pubkey > last_output_pubkey)) {
        return false;
      }
      last_output_pubkey = output_pubkey;
    }

    return true;
}

bool ver_rct_non_semantics_simple_cached
(
    transaction& tx,
    const rct::ctkeyM& mix_ring,
    rct_ver_cache_t& cache,
    const std::uint8_t rct_type_to_cache,
    uint8_t hf_version
)
{
    // Hello future Monero dev! If you got this assert, read the following carefully:
    //
    // For this version of RCT, the way we guaranteed that verification caches do not generate false
    // positives (and thus possibly enabling double spends) is we take a hash of two things. One,
    // we use get_transaction_hash() which gives us a (cryptographically secure) unique
    // representation of all "knobs" controlled by the possibly malicious constructor of the
    // transaction. Two, we take a hash of all *previously validated* blockchain data referenced by
    // this transaction which is required to validate the ring signature. In our case, this is the
    // mixring. Future versions of the protocol may differ in this regard, but if this assumptions
    // holds true in the future, enable the verification hash by modifying the `untested_tx`
    // condition below.
    const bool untested_tx = tx.version > TRANSACTION_VERSION_ENABLE_TOKENS || tx.rct_signatures.type > rct::RCTTypeSalviumOne;
    if (untested_tx) { MERROR("Unknown TX type. Make sure RCT cache works correctly with this type and then enable it in the code here."); return false; }

    // Don't cache older (or newer) rctSig types
    // This cache only makes sense when it caches data from mempool first,
    // so only "current fork version-enabled" RCT types need to be cached
    if (tx.rct_signatures.type != rct_type_to_cache)
    {
        MDEBUG("RCT cache: tx " << get_transaction_hash(tx) << " skipped");
        return expand_tx_and_ver_rct_non_sem(tx, mix_ring, hf_version);
    }

    // Generate unique hash for tx+mix_ring pair
    const bool enforce_spend_authority = hf_version >= HF_VERSION_AUDIT_RECONCILIATION;
    const crypto::hash tx_mixring_hash = calc_tx_mixring_hash(tx, mix_ring, enforce_spend_authority);

    // Search cache for successful verification of same TX + mix ring combination
    if (cache.has(tx_mixring_hash))
    {
        MDEBUG("RCT cache: tx " << get_transaction_hash(tx) << " hit");
        return true;
    }

    // We had a cache miss, so now we must expand the mix ring and do full verification
    MDEBUG("RCT cache: tx " << get_transaction_hash(tx) << " missed");
    if (!expand_tx_and_ver_rct_non_sem(tx, mix_ring, hf_version))
    {
        return false;
    }

    // At this point, the TX RCT verified successfully, so add it to the cache and return true
    cache.add(tx_mixring_hash);

    return true;
}

} // namespace cryptonote
