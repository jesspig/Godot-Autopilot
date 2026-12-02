#include "core/transport/ipc_framing.hpp"

#include <cstdint>
#include <cstdlib>
#include <limits>
#include <string>

namespace godot_autopilot {
namespace ipc_framing {

namespace {

constexpr std::size_t kMinFrameBytes = 1024;
constexpr std::size_t kMaxFrameBytesLimit = 16 * 1024 * 1024;

std::size_t g_unauthenticated_frame_bytes = kMaxUnauthenticatedFrameBytes;
std::size_t g_authenticated_frame_bytes = kMaxFrameBytes;

bool parse_frame_limit(const char *name, std::size_t fallback,
                       std::size_t &out, std::string &error) {
  const char *raw = std::getenv(name);
  if (raw == nullptr || *raw == '\0') {
    out = fallback;
    return true;
  }
  std::size_t value = 0;
  for (const char *p = raw; *p != '\0'; ++p) {
    if (*p < '0' || *p > '9') {
      error = std::string(name) + " must be a decimal byte count";
      return false;
    }
    const std::size_t digit = static_cast<std::size_t>(*p - '0');
    if (value > (std::numeric_limits<std::size_t>::max() - digit) / 10) {
      error = std::string(name) + " is out of range";
      return false;
    }
    value = value * 10 + digit;
  }
  if (value < kMinFrameBytes || value > kMaxFrameBytesLimit) {
    error = std::string(name) + " must be between " +
            std::to_string(kMinFrameBytes) + " and " +
            std::to_string(kMaxFrameBytesLimit);
    return false;
  }
  out = value;
  return true;
}

} // namespace

std::size_t max_frame_bytes(bool authenticated) {
  return authenticated ? g_authenticated_frame_bytes
                       : g_unauthenticated_frame_bytes;
}

bool load_frame_limits(std::size_t unauthenticated_bytes,
                       std::size_t authenticated_bytes, std::string &error) {
  if (unauthenticated_bytes < kMinFrameBytes ||
      unauthenticated_bytes > kMaxFrameBytesLimit ||
      authenticated_bytes < kMinFrameBytes ||
      authenticated_bytes > kMaxFrameBytesLimit ||
      unauthenticated_bytes > authenticated_bytes) {
    error = "IPC frame limits must be between " +
            std::to_string(kMinFrameBytes) + " and " +
            std::to_string(kMaxFrameBytesLimit) +
            ", with the unauthenticated limit not exceeding the authenticated limit";
    return false;
  }
  std::size_t resolved_unauthenticated = unauthenticated_bytes;
  std::size_t resolved_authenticated = authenticated_bytes;
  if (!parse_frame_limit("GDA_IPC_UNAUTH_FRAME_BYTES", unauthenticated_bytes,
                         resolved_unauthenticated, error)) {
    return false;
  }
  if (!parse_frame_limit("GDA_IPC_AUTH_FRAME_BYTES", authenticated_bytes,
                         resolved_authenticated, error)) {
    return false;
  }
  if (resolved_unauthenticated > resolved_authenticated) {
    error = "GDA_IPC_UNAUTH_FRAME_BYTES must not exceed GDA_IPC_AUTH_FRAME_BYTES";
    return false;
  }
  g_unauthenticated_frame_bytes = resolved_unauthenticated;
  g_authenticated_frame_bytes = resolved_authenticated;
  return true;
}

ExtractedFrames extract_frames(const std::string &buffer,
                               std::size_t max_frame_bytes) {
  ExtractedFrames result;
  std::size_t start = 0;
  while (true) {
    const std::size_t newline = buffer.find('\n', start);
    if (newline == std::string::npos) {
      result.remainder = buffer.substr(start);
      break;
    }
    const std::size_t length = newline - start;
    if (length > max_frame_bytes) {
      result.overflow = true;
      result.remainder.clear();
      return result;
    }
    std::string frame = buffer.substr(start, length);
    if (!frame.empty() && frame.back() == '\r') {
      frame.pop_back();
    }
    if (!frame.empty()) {
      result.frames.push_back(std::move(frame));
    }
    start = newline + 1;
  }
  if (result.remainder.size() > max_frame_bytes) {
    result.overflow = true;
    result.remainder.clear();
  }
  return result;
}

ExtractedFrames extract_length_prefixed(const std::string &buffer,
                                        std::size_t max_frame_bytes) {
  ExtractedFrames result;
  std::size_t offset = 0;
  while (buffer.size() - offset >= 4) {
    const std::uint32_t size =
        (static_cast<std::uint32_t>(
             static_cast<unsigned char>(buffer[offset])) << 24) |
        (static_cast<std::uint32_t>(
             static_cast<unsigned char>(buffer[offset + 1])) << 16) |
        (static_cast<std::uint32_t>(
             static_cast<unsigned char>(buffer[offset + 2])) << 8) |
        static_cast<std::uint32_t>(
            static_cast<unsigned char>(buffer[offset + 3]));
    if (size > max_frame_bytes) {
      result.overflow = true;
      result.remainder.clear();
      return result;
    }
    if (buffer.size() - offset - 4 < size) {
      break;
    }
    result.frames.emplace_back(buffer, offset + 4, size);
    offset += 4 + size;
  }
  result.remainder = buffer.substr(offset);
  return result;
}

std::string encode_length_prefixed(const std::string &payload) {
  const std::uint32_t size = static_cast<std::uint32_t>(payload.size());
  std::string frame;
  frame.reserve(4 + payload.size());
  frame.push_back(static_cast<char>((size >> 24) & 0xFFu));
  frame.push_back(static_cast<char>((size >> 16) & 0xFFu));
  frame.push_back(static_cast<char>((size >> 8) & 0xFFu));
  frame.push_back(static_cast<char>(size & 0xFFu));
  frame.append(payload);
  return frame;
}

} // namespace ipc_framing
} // namespace godot_autopilot