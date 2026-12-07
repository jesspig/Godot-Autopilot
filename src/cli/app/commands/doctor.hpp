#pragma once

#include "app/commands/context.hpp"

namespace gda {
namespace cli {
namespace app {

int doctor_run(const CommandContext& context);
int doctor_diagnose(const CommandContext& context);

}  // namespace app
}  // namespace cli
}  // namespace gda
