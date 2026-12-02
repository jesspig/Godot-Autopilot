#ifndef GODOT_AUTOPILOT_IPC_FRAMING_HPP
#define GODOT_AUTOPILOT_IPC_FRAMING_HPP

#include <cstddef>
#include <string>
#include <vector>

namespace godot_autopilot {
namespace ipc_framing {

constexpr std::size_t kMaxFrameBytes = 4 * 1024 * 1024;
constexpr std::size_t kMaxUnauthenticatedFrameBytes = 8192;
constexpr std::size_t kLengthPrefixBytes = 4;

inline constexpr std::size_t max_wire_buffer_bytes() {
  return kMaxFrameBytes + kLengthPrefixBytes;
}

std::size_t max_frame_bytes(bool authenticated);
bool load_frame_limits(std::size_t unauthenticated_bytes,
                       std::size_t authenticated_bytes,
                       std::string &error);

struct ExtractedFrames {
  std::vector<std::string> frames;
  std::string remainder;
  bool overflow{false};
};

ExtractedFrames extract_frames(
    const std::string &buffer,
    std::size_t max_frame_bytes = kMaxFrameBytes);

ExtractedFrames extract_length_prefixed(
    const std::string &buffer,
    std::size_t max_frame_bytes = kMaxFrameBytes);

std::string encode_length_prefixed(const std::string &payload);

} // namespace ipc_framing
} // namespace godot_autopilot

#endif