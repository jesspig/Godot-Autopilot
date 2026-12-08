#pragma once

#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace spec {

inline constexpr std::string_view kDoctorParts0Tools[] = {
    "doctor_run",
};
inline constexpr FlagSpec kDoctorParts0Flags[] = {
    FlagSpec{"--offline", FlagType::kBoolean, FlagScope::kCommand, "Never use the network", nullptr, 0},
    FlagSpec{"--ci", FlagType::kBoolean, FlagScope::kCommand, "Stable machine-readable checks with codes and remediation", nullptr, 0},
};

inline constexpr std::string_view kDoctorParts1Tools[] = {
    "doctor_diagnose",
};
inline constexpr FlagSpec kDoctorParts1Flags[] = {
    FlagSpec{"--ci", FlagType::kBoolean, FlagScope::kCommand, "Stable machine-readable checks with codes and remediation", nullptr, 0},
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr CommandSpec kDoctorCommands[] = {
    CommandSpec{"doctor", "run", "Run environment diagnostics", kDoctorParts0Tools, 1, nullptr, 0, kDoctorParts0Flags, 2, RiskLevel::kNone, false},
    CommandSpec{"doctor", "diagnose", "Diagnose one target instance", kDoctorParts1Tools, 1, nullptr, 0, kDoctorParts1Flags, 4, RiskLevel::kNone, false},
};

inline constexpr std::size_t kDoctorCommandCount = 2;

}  // namespace spec
}  // namespace cli
}  // namespace gda
