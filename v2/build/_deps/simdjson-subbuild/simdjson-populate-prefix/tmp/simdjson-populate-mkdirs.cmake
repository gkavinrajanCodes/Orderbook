# Distributed under the OSI-approved BSD 3-Clause License.  See accompanying
# file Copyright.txt or https://cmake.org/licensing for details.

cmake_minimum_required(VERSION 3.5)

file(MAKE_DIRECTORY
  "/home/gkr/Orderbook/v2/build/_deps/simdjson-src"
  "/home/gkr/Orderbook/v2/build/_deps/simdjson-build"
  "/home/gkr/Orderbook/v2/build/_deps/simdjson-subbuild/simdjson-populate-prefix"
  "/home/gkr/Orderbook/v2/build/_deps/simdjson-subbuild/simdjson-populate-prefix/tmp"
  "/home/gkr/Orderbook/v2/build/_deps/simdjson-subbuild/simdjson-populate-prefix/src/simdjson-populate-stamp"
  "/home/gkr/Orderbook/v2/build/_deps/simdjson-subbuild/simdjson-populate-prefix/src"
  "/home/gkr/Orderbook/v2/build/_deps/simdjson-subbuild/simdjson-populate-prefix/src/simdjson-populate-stamp"
)

set(configSubDirs )
foreach(subDir IN LISTS configSubDirs)
    file(MAKE_DIRECTORY "/home/gkr/Orderbook/v2/build/_deps/simdjson-subbuild/simdjson-populate-prefix/src/simdjson-populate-stamp/${subDir}")
endforeach()
if(cfgdir)
  file(MAKE_DIRECTORY "/home/gkr/Orderbook/v2/build/_deps/simdjson-subbuild/simdjson-populate-prefix/src/simdjson-populate-stamp${cfgdir}") # cfgdir has leading slash
endif()
