cmake_minimum_required(VERSION 3.25)

# Four big-endian 16-bit samples per literal, most significant sample first.
# The numeric value of each word is independent of the build host's byte order.
file(SIZE "${INPUT}" bytes)
math(EXPR remainder "${bytes} % 8")
if(bytes EQUAL 0 OR NOT remainder EQUAL 0)
  message(FATAL_ERROR "Expected a nonempty sample bank padded to a multiple of 8 bytes in ${INPUT}")
endif()

file(WRITE "${OUTPUT}.tmp"
  "#include <cstdint>\n"
  "namespace app::music::bank {\n"
  "extern const std::uint64_t samples[] = {\n")

# Bound CMake's working memory and the line length passed to the compiler.
set(chunk 4096)
set(offset 0)
while(offset LESS bytes)
  file(READ "${INPUT}" hex OFFSET ${offset} LIMIT ${chunk} HEX)
  string(REGEX REPLACE "(................)" "0x\\1ULL," words "${hex}")
  file(APPEND "${OUTPUT}.tmp" "${words}\n")
  math(EXPR offset "${offset} + ${chunk}")
endwhile()

file(APPEND "${OUTPUT}.tmp"
  "};\nextern const std::uint64_t frames = sizeof(samples) / 2;\n}\n")
file(RENAME "${OUTPUT}.tmp" "${OUTPUT}")
