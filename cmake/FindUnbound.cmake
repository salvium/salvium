# Copyright (c) 2014-2023, The Monero Project
# All rights reserved.
# 
# Redistribution and use in source and binary forms, with or without modification, are
# permitted provided that the following conditions are met:
# 
# 1. Redistributions of source code must retain the above copyright notice, this list of
#    conditions and the following disclaimer.
# 
# 2. Redistributions in binary form must reproduce the above copyright notice, this list
#    of conditions and the following disclaimer in the documentation and/or other
#    materials provided with the distribution.
# 
# 3. Neither the name of the copyright holder nor the names of its contributors may be
#    used to endorse or promote products derived from this software without specific
#    prior written permission.
# 
# THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY
# EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
# MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL
# THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
# SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
# PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
# INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT,
# STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF
# THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

MESSAGE(STATUS "Looking for libunbound")

set(_UNBOUND_ROOT_HINTS
  ${UNBOUND_ROOT}
  $ENV{UNBOUND_ROOT}
)

if (_UNBOUND_ROOT_HINTS)
  find_path(UNBOUND_INCLUDE_DIR
    NAMES unbound.h
    PATHS ${_UNBOUND_ROOT_HINTS}
    PATH_SUFFIXES include include/unbound
    NO_DEFAULT_PATH)
endif()

if (NOT UNBOUND_INCLUDE_DIR)
  find_path(UNBOUND_INCLUDE_DIR
    NAMES unbound.h
    PATH_SUFFIXES include include/unbound
    PATHS "${PROJECT_SOURCE_DIR}" /usr/local /usr)
endif()

if (_UNBOUND_ROOT_HINTS)
  find_library(UNBOUND_LIBRARIES
    NAMES unbound
    PATHS ${_UNBOUND_ROOT_HINTS}
    PATH_SUFFIXES lib lib64
    NO_DEFAULT_PATH)
endif()

if (NOT UNBOUND_LIBRARIES)
  find_library(UNBOUND_LIBRARIES NAMES unbound)
endif()

if (UNBOUND_INCLUDE_DIR)
  foreach(_component MAJOR MINOR MICRO)
    file(STRINGS "${UNBOUND_INCLUDE_DIR}/unbound.h" _UNBOUND_VERSION_${_component}_LINE
      REGEX "^#define UNBOUND_VERSION_${_component} [0-9]+$")
    string(REGEX REPLACE ".* ([0-9]+)$" "\\1" UNBOUND_VERSION_${_component}
      "${_UNBOUND_VERSION_${_component}_LINE}")
  endforeach()
  set(UNBOUND_VERSION
    "${UNBOUND_VERSION_MAJOR}.${UNBOUND_VERSION_MINOR}.${UNBOUND_VERSION_MICRO}")

  if (UNBOUND_VERSION VERSION_LESS "1.26.3")
    message(FATAL_ERROR
      "libunbound ${UNBOUND_VERSION} is vulnerable; Salvium requires 1.26.3 or newer")
  endif()
endif()

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(Unbound
  REQUIRED_VARS UNBOUND_INCLUDE_DIR UNBOUND_LIBRARIES
  VERSION_VAR UNBOUND_VERSION)

mark_as_advanced(UNBOUND_INCLUDE_DIR UNBOUND_LIBRARIES)
