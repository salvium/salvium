# RapidJSON is pinned as a submodule because changing that revision would make
# existing source checkouts unable to fetch an unmerged security fix.  Copy the
# headers into the build tree and apply the candidate upstream correction from
# Tencent/rapidjson commit 24e0cea09a3cef4252cf9664197b3ad1c8206695.

set(_salvium_rapidjson_source "${CMAKE_CURRENT_SOURCE_DIR}/external/rapidjson/include")
set(SALVIUM_RAPIDJSON_INCLUDE_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/rapidjson/include")

if(NOT EXISTS "${_salvium_rapidjson_source}/rapidjson/document.h")
  message(FATAL_ERROR "RapidJSON submodule headers are missing")
endif()

file(REMOVE_RECURSE "${SALVIUM_RAPIDJSON_INCLUDE_DIR}")
file(MAKE_DIRECTORY "${SALVIUM_RAPIDJSON_INCLUDE_DIR}")
file(COPY "${_salvium_rapidjson_source}/" DESTINATION "${SALVIUM_RAPIDJSON_INCLUDE_DIR}")

function(salvium_rapidjson_replace relative_path expected replacement)
  set(path "${SALVIUM_RAPIDJSON_INCLUDE_DIR}/${relative_path}")
  file(READ "${path}" contents)
  string(FIND "${contents}" "${expected}" offset)
  if(offset EQUAL -1)
    message(FATAL_ERROR "RapidJSON security patch no longer applies to ${relative_path}")
  endif()
  string(REPLACE "${expected}" "${replacement}" contents "${contents}")
  file(WRITE "${path}" "${contents}")
endfunction()

salvium_rapidjson_replace(
  "rapidjson/internal/diyfp.h"
  [=[    RAPIDJSON_ASSERT(index < 87);
    return DiyFp(kCachedPowers_F[index], kCachedPowers_E[index]);]=]
  [=[    if (index >= 87)
        index = 86;
    return DiyFp(kCachedPowers_F[index], kCachedPowers_E[index]);]=])

salvium_rapidjson_replace(
  "rapidjson/internal/diyfp.h"
  [=[    RAPIDJSON_ASSERT(exp >= -348);
    unsigned index = static_cast<unsigned>(exp + 348) / 8u;]=]
  [=[    if (exp < -348)
        exp = -348;
    else if (exp > 347)
        exp = 347;
    unsigned index = static_cast<unsigned>(exp + 348) / 8u;]=])

salvium_rapidjson_replace(
  "rapidjson/internal/strtod.h"
  [=[    dExp += remaining;

    int actualExp;]=]
  [=[    dExp += remaining;

    if (dExp < -348) {
        *result = 0.0;
        return true;
    }
    if (dExp > 347) {
        *result = std::numeric_limits<double>::infinity();
        return true;
    }

    int actualExp;]=])

salvium_rapidjson_replace(
  "rapidjson/internal/strtod.h"
  [=[    RAPIDJSON_ASSERT(length >= decimalPosition);
    RAPIDJSON_ASSERT(length - decimalPosition <= INT_MAX);]=]
  [=[    if (decimalPosition > length)
        decimalPosition = length;
    RAPIDJSON_ASSERT(length >= decimalPosition);
    RAPIDJSON_ASSERT(length - decimalPosition <= INT_MAX);]=])

unset(_salvium_rapidjson_source)
