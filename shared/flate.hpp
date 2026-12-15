#pragma once
// Decompressing FlateDecode data (zlib, RFC 1950/1951) for the few places the engine reads streams of a PDF itself.
#include <cstddef>
#include <vector>

namespace flate {

// Inflates zlib data (or raw deflate data when there is no zlib header) into `out`. False when the data is damaged or
// would grow past `limit` bytes; `out` then holds what was decoded so far.
bool inflate(const unsigned char* data, size_t size, std::vector<unsigned char>& out, size_t limit = size_t(64) << 20);

} // namespace flate
