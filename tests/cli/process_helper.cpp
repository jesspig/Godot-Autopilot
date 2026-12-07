#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#ifndef _WIN32
#include <csignal>
#endif

namespace {

void sleep_millis(int millis) { std::this_thread::sleep_for(std::chrono::milliseconds(millis)); }

void ignore_termination() {
#ifndef _WIN32
  std::signal(SIGTERM, SIG_IGN);
#endif
}

int run_sleep(int argc, char** argv) {
  const int millis = argc > 2 ? std::atoi(argv[2]) : 1000;
  if (argc > 3 && std::strcmp(argv[3], "ignore-term") == 0) ignore_termination();
  sleep_millis(millis);
  return 0;
}

int run_print(int argc, char** argv) {
  const char* text = argc > 2 ? argv[2] : "helper";
  std::fputs(text, stdout);
  std::fputc('\n', stdout);
  std::fflush(stdout);
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    sleep_millis(60000);
    return 0;
  }
  const std::string mode(argv[1]);
  if (mode == "--version") {
    std::fputs("4.7.stable.official.helper\n", stdout);
    std::fflush(stdout);
    return 0;
  }
  if (!mode.empty() && mode[0] == '-') {
    sleep_millis(60000);
    return 0;
  }
  if (mode == "version") {
    std::fputs("4.7.stable.official.helper\n", stdout);
    std::fflush(stdout);
    return 0;
  }
  if (mode == "version-sleep") {
    std::fputs("4.7.stable.official.helper\n", stdout);
    std::fflush(stdout);
    sleep_millis(argc > 2 ? std::atoi(argv[2]) : 60000);
    return 0;
  }
  if (mode == "sleep") return run_sleep(argc, argv);
  if (mode == "print") return run_print(argc, argv);
  if (mode == "print-sleep") {
    const int printed = run_print(argc, argv);
    if (printed != 0) return printed;
    if (argc > 4 && std::strcmp(argv[4], "ignore-term") == 0) ignore_termination();
    sleep_millis(argc > 3 ? std::atoi(argv[3]) : 1000);
    return 0;
  }
  if (mode == "exit") return argc > 2 ? std::atoi(argv[2]) : 0;
  return 2;
}
