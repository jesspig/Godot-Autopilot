#include "services/archive/inflate.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace gda {
namespace cli {
namespace services {
namespace archive {
namespace {

struct BitReader {
  std::string_view data;
  std::size_t position = 0;
  std::uint32_t bit_buffer = 0;
  int bit_count = 0;
  bool failed = false;

  bool need(int bits) {
    while (bit_count < bits) {
      if (position >= data.size()) {
        failed = true;
        return false;
      }
      bit_buffer |= static_cast<std::uint32_t>(static_cast<unsigned char>(data[position])) << bit_count;
      ++position;
      bit_count += 8;
    }
    return true;
  }

  std::uint32_t take(int bits) {
    if (bits == 0) return 0;
    if (!need(bits)) return 0;
    const std::uint32_t value = bit_buffer & ((1u << bits) - 1u);
    bit_buffer >>= bits;
    bit_count -= bits;
    return value;
  }

  void align() {
    bit_buffer = 0;
    bit_count = 0;
  }
};

struct Huffman {
  std::vector<int> counts;
  std::vector<int> symbols;

  void build(const std::vector<int>& lengths) {
    counts.assign(16, 0);
    symbols.assign(lengths.size(), 0);
    for (const int length : lengths) {
      if (length > 15) return;
      if (length > 0) ++counts[static_cast<std::size_t>(length)];
    }
    std::vector<int> offsets(16, 0);
    for (std::size_t length = 1; length < 16; ++length) {
      offsets[length] = offsets[length - 1] + counts[length - 1];
    }
    for (std::size_t symbol = 0; symbol < lengths.size(); ++symbol) {
      if (lengths[symbol] == 0) continue;
      symbols[static_cast<std::size_t>(offsets[static_cast<std::size_t>(lengths[symbol])]++)] =
          static_cast<int>(symbol);
    }
  }

  int decode(BitReader& reader) const {
    int code = 0;
    int first = 0;
    int index = 0;
    for (int length = 1; length < 16; ++length) {
      if (!reader.need(1)) return -1;
      code |= static_cast<int>(reader.take(1));
      const int count = counts[static_cast<std::size_t>(length)];
      if (code - first < count) {
        const std::size_t position = static_cast<std::size_t>(index + (code - first));
        return position < symbols.size() ? symbols[position] : -1;
      }
      index += count;
      first = (first + count) << 1;
      code <<= 1;
    }
    return -1;
  }
};

constexpr int kLengthBase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr int kLengthExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                  2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr int kDistanceBase[30] = {1,    2,    3,    4,    5,    7,     9,     13,    17,  25,
                                   33,   49,   65,   97,   129,  193,   257,   385,   513, 769,
                                   1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr int kDistanceExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                    6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

bool build_fixed_literal(Huffman& literal, Huffman& distance) {
  std::vector<int> literal_lengths(288, 0);
  for (int symbol = 0; symbol < 144; ++symbol) literal_lengths[static_cast<std::size_t>(symbol)] = 8;
  for (int symbol = 144; symbol < 256; ++symbol) literal_lengths[static_cast<std::size_t>(symbol)] = 9;
  for (int symbol = 256; symbol < 280; ++symbol) literal_lengths[static_cast<std::size_t>(symbol)] = 7;
  for (int symbol = 280; symbol < 288; ++symbol) literal_lengths[static_cast<std::size_t>(symbol)] = 8;
  literal.build(literal_lengths);
  std::vector<int> distance_lengths(30, 5);
  distance.build(distance_lengths);
  return true;
}

bool read_dynamic_tables(BitReader& reader, Huffman& literal, Huffman& distance) {
  const int literal_count = static_cast<int>(reader.take(5)) + 257;
  const int distance_count = static_cast<int>(reader.take(5)) + 1;
  const int code_count = static_cast<int>(reader.take(4)) + 4;
  if (literal_count > 286 || distance_count > 30) return false;
  constexpr int kOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
  std::vector<int> code_lengths(19, 0);
  for (int index = 0; index < code_count; ++index) code_lengths[static_cast<std::size_t>(kOrder[index])] =
      static_cast<int>(reader.take(3));
  Huffman code_huffman;
  code_huffman.build(code_lengths);
  std::vector<int> lengths;
  lengths.reserve(static_cast<std::size_t>(literal_count + distance_count));
  while (static_cast<int>(lengths.size()) < literal_count + distance_count) {
    const int symbol = code_huffman.decode(reader);
    if (symbol < 0) return false;
    if (symbol < 16) {
      lengths.push_back(symbol);
      continue;
    }
    if (symbol == 16) {
      if (lengths.empty()) return false;
      const int repeat = 3 + static_cast<int>(reader.take(2));
      const int previous = lengths.back();
      for (int index = 0; index < repeat; ++index) lengths.push_back(previous);
      continue;
    }
    if (symbol == 17) {
      const int repeat = 3 + static_cast<int>(reader.take(3));
      for (int index = 0; index < repeat; ++index) lengths.push_back(0);
      continue;
    }
    const int repeat = 11 + static_cast<int>(reader.take(7));
    for (int index = 0; index < repeat; ++index) lengths.push_back(0);
  }
  if (static_cast<int>(lengths.size()) != literal_count + distance_count) return false;
  std::vector<int> literal_lengths(lengths.begin(), lengths.begin() + literal_count);
  std::vector<int> distance_lengths(lengths.begin() + literal_count, lengths.end());
  literal.build(literal_lengths);
  distance.build(distance_lengths);
  return true;
}

bool inflate_codes(BitReader& reader, const Huffman& literal, const Huffman& distance, std::string& out) {
  for (;;) {
    const int symbol = literal.decode(reader);
    if (symbol < 0) return false;
    if (symbol < 256) {
      if (out.size() >= kInflateMaxOutputBytes) return false;
      out.push_back(static_cast<char>(symbol));
      continue;
    }
    if (symbol == 256) return true;
    if (symbol > 285) return false;
    const int length_index = symbol - 257;
    const int length = kLengthBase[length_index] + static_cast<int>(reader.take(kLengthExtra[length_index]));
    const int distance_symbol = distance.decode(reader);
    if (distance_symbol < 0 || distance_symbol > 29) return false;
    const int distance_value =
        kDistanceBase[distance_symbol] + static_cast<int>(reader.take(kDistanceExtra[distance_symbol]));
    if (distance_value <= 0 || static_cast<std::size_t>(distance_value) > out.size()) return false;
    if (out.size() + static_cast<std::size_t>(length) > kInflateMaxOutputBytes) return false;
    for (int index = 0; index < length; ++index) {
      out.push_back(out[out.size() - static_cast<std::size_t>(distance_value)]);
    }
  }
}

}  // namespace

bool inflate_raw(std::string_view input, std::string& out, std::string& error) {
  out.clear();
  error.clear();
  BitReader reader;
  reader.data = input;
  bool final_block = false;
  while (!final_block) {
    final_block = reader.take(1) != 0;
    const int type = static_cast<int>(reader.take(2));
    if (reader.failed) {
      error = "truncated deflate stream";
      return false;
    }
    if (type == 0) {
      reader.align();
      if (reader.position + 4 > input.size()) {
        error = "truncated deflate stored block";
        return false;
      }
      const std::uint32_t length = static_cast<std::uint32_t>(static_cast<unsigned char>(input[reader.position])) |
                                   (static_cast<std::uint32_t>(static_cast<unsigned char>(input[reader.position + 1]))
                                    << 8);
      reader.position += 4;
      if (reader.position + length > input.size()) {
        error = "truncated deflate stored block payload";
        return false;
      }
      if (out.size() + length > kInflateMaxOutputBytes) {
        error = "deflate output exceeds the limit";
        return false;
      }
      out.append(input.substr(reader.position, length));
      reader.position += length;
      continue;
    }
    if (type == 1 || type == 2) {
      Huffman literal;
      Huffman distance;
      if (type == 1) {
        build_fixed_literal(literal, distance);
      } else if (!read_dynamic_tables(reader, literal, distance)) {
        error = "invalid deflate dynamic tables";
        return false;
      }
      if (!inflate_codes(reader, literal, distance, out)) {
        error = "invalid deflate block";
        return false;
      }
      continue;
    }
    error = "invalid deflate block type";
    return false;
  }
  return true;
}

}  // namespace archive
}  // namespace services
}  // namespace cli
}  // namespace gda
