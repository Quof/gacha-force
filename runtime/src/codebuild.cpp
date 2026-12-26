#include "codebuild.hpp"

#include "disc.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace gatcha {
namespace {

fs::path to_path(const std::string& s) { return reinterpret_cast<const char8_t*>(s.c_str()); }
std::string to_string(const fs::path& p) {
  const std::u8string s = p.generic_u8string();
  return {s.begin(), s.end()};
}

#if defined(_WIN32)
constexpr const char *kLibrary = ".dll", *kProgram = ".exe";
#else
constexpr const char *kLibrary = ".so", *kProgram = "";
#endif

// Runs a program in `base`, without a window, and waits. All its paths are relative to `base`: that one
// may have any character, and not all the tools could open it.
// Stops it if the player cancels.
bool run_tool(const std::string& base, const std::vector<std::string>& args, std::string& output, const Progress& progress) {
  std::vector<const char*> list;
  const std::string program = base + args[0];
  list.push_back(program.c_str());
  for (size_t i = 1; i < args.size(); ++i)
    list.push_back(args[i].c_str());
  list.push_back(nullptr);
  const SDL_PropertiesID p = SDL_CreateProperties();
  SDL_SetPointerProperty(p, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, list.data());
  SDL_SetStringProperty(p, SDL_PROP_PROCESS_CREATE_WORKING_DIRECTORY_STRING, base.c_str());
  SDL_SetBooleanProperty(p, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
  SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
  SDL_SetBooleanProperty(p, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
  SDL_Process* const process = SDL_CreateProcessWithProperties(p);
  SDL_DestroyProperties(p);
  if (!process) {
    output = SDL_GetError();
    return false;
  }
  int code = -1;
  SDL_IOStream* const messages = SDL_GetProcessOutput(process);  // does not wait
  for (bool ended = false; !ended;) {
    if (progress.cancel)
      SDL_KillProcess(process, true);
    ended = SDL_WaitProcess(process, false, &code);
    char part[4096];
    size_t n = 0;
    while (messages && (n = SDL_ReadIO(messages, part, sizeof part)) > 0)
      output.append(part, n);
    if (!ended)
      SDL_Delay(5);
  }
  SDL_DestroyProcess(process);
  return code == 0;
}

std::string last_lines(const std::string& text) { return text.size() > 1500 ? "..." + text.substr(text.size() - 1500) : text; }

}  // namespace

const GatchaCode* load_code(const std::string& base, const std::string& language, std::span<const uint8_t> dol) {
  SDL_SharedObject* const library = SDL_LoadObject((base + "code-" + language + kLibrary).c_str());
  if (!library)
    return nullptr;
  const auto get = reinterpret_cast<GatchaCodeFunction>(SDL_LoadFunction(library, GATCHA_CODE_SYMBOL));
  const GatchaCode* const code = get ? get() : nullptr;
  if (code && code->version == GATCHA_CODE_VERSION && code->state_size == sizeof(CPUState) && code->dol_size == dol.size() &&
      code->dol_fnv1a64 == fnv1a64(dol))
    return code;
  SDL_UnloadObject(library);
  return nullptr;
}

void build_code(const std::string& base, const std::string& language, std::span<const uint8_t> dol, Progress& progress) {
  const std::string work = "code-build-" + language, tools = "build/";
  const fs::path root = to_path(base);
  std::error_code ec;
  const auto finish = [&](bool ok, const std::string& why = {}) {
    if (!ok)
      progress.fail(why);
    if (ok || progress.cancel)
      fs::remove_all(root / work, ec);
    progress.ok = ok;
    progress.finished = true;
  };
  for (const char* needed : {"build/dolrecomp", "build/toolchain/bin/clang-23"})
    if (!fs::exists(root / (std::string(needed) + kProgram), ec))
      return finish(false, std::string("This copy does not have the tools to prepare the game (") + needed + ").");
  fs::remove_all(root / work, ec);
  fs::create_directories(root / work / "dol", ec);
  fs::create_directories(root / work / "obj", ec);
  if (ec)
    return finish(false, "The folder of the game cannot be written to. Move it somewhere else, like your documents.\n\n" + ec.message());
  if (const auto space = fs::space(root, ec); !ec && space.available < (900ull << 20))
    return finish(false, "At least 900 MB of free disk space are needed while the game is prepared.");
  {
    std::ofstream out(root / work / "dol/main.dol", std::ios::binary);
    out.write(reinterpret_cast<const char*>(dol.data()), std::streamsize(dol.size()));
    std::ofstream info(root / work / "dol/dol_info.h");
    char text[160];
    std::snprintf(text, sizeof text, "#define GATCHA_DOL_SIZE %zuu\n#define GATCHA_DOL_FNV1A64 0x%016" PRIX64 "ull\n", dol.size(),
                  fnv1a64(dol));
    info << text;
    if (!out.flush() || !info.flush())
      return finish(false, "Cannot write in the folder of the game.");
  }

  // 1. From the machine code of the disc to C.
  const int cores = std::max(1, SDL_GetNumLogicalCPUCores());
  std::string output;
  if (!run_tool(base, {tools + "dolrecomp" + kProgram, "-j" + std::to_string(cores), "--backend=c", "--cpu", "gekko", "--gamecube",
                       "--c-direct-calls", "--entry-hooks", tools + "hooks-" + language + ".txt", work + "/dol/main.dol", work + "/out"},
                output, progress))
    return finish(false, "The code of the disc could not be translated.\n\n" + last_lines(output));

  // 2. The C, in as many programs at a time as the computer can take.
  // -O1 takes half the time of -O2 or -O3 and the game, 8 % more (at more than ten times its speed).
  std::vector<std::string> sources{tools + "module/module_glue.c"};
  for (const char* f : {"cpu", "cpu_exception", "cpu_interpreter", "cpu_interpreter_float", "cpu_interpreter_integer", "cpu_interpreter_table"})
    sources.push_back(tools + "module/GXRuntime/src/core/" + f + ".c");
  const std::string generated = work + "/out/generated";
  std::vector<std::string> chunks;
  for (const auto& e : fs::directory_iterator(root / generated / "chunks", ec))
    if (e.path().extension() == ".c")
      chunks.push_back(generated + "/chunks/" + to_string(e.path().filename()));
  if (chunks.empty())
    return finish(false, "The translation of the disc produced nothing.\n\n" + last_lines(output));
  std::sort(chunks.begin(), chunks.end());
  sources.insert(sources.end(), chunks.begin(), chunks.end());
  progress.total = int(sources.size()) + 1;
  const std::vector<std::string> compile = {
      tools + "toolchain/bin/clang-23" + kProgram, "-O1", "-DNDEBUG", "-DDOLRECOMP_NO_MEM_WRITE_JOURNAL",
      "-DDOLRECOMP_CPU_HEADER=\"core/cpu.h\"", "-ffp-contract=off", "-fno-fast-math", "-w", "-I" + generated, "-I" + work + "/dol",
      "-I" + tools + "module/GXRuntime/include", "-I" + tools + "module/GXRuntime/src", "-I" + tools + "module"};
  std::atomic<size_t> next{0};
  std::vector<std::thread> workers;
  const int at_once = std::clamp(std::min(cores, SDL_GetSystemRAM() / 600), 1, 32);
  for (int w = 0; w < at_once; ++w)
    workers.emplace_back([&] {
      SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
      for (size_t i; !progress.cancel && progress.error().empty() && (i = next++) < sources.size();) {
        auto args = compile;
        args.insert(args.end(), {"-c", sources[i], "-o", work + "/obj/" + std::to_string(i) + ".o"});
        std::string messages;
        if (!run_tool(base, args, messages, progress))
          progress.fail("The code of the game could not be compiled (" + sources[i] + ").\n\n" + last_lines(messages));
        ++progress.done;
      }
    });
  for (auto& w : workers)
    w.join();
  if (progress.cancel || !progress.error().empty())
    return finish(false);

  // 3. The library, put in its place only when it is complete.
  {
    std::ofstream list(root / work / "objects.txt");
    for (size_t i = 0; i < sources.size(); ++i)
      list << work << "/obj/" << i << ".o\n";
  }
  const std::string library = "code-" + language + kLibrary;
  if (!run_tool(base, {tools + "toolchain/bin/clang-23" + kProgram, "-shared", "-static", "-s", "-o", work + "/" + library, "@" + work + "/objects.txt"},
                output, progress))
    return finish(false, "The code of the game could not be linked.\n\n" + last_lines(output));
  fs::rename(root / work / library, root / library, ec);
  if (ec)
    return finish(false, "Cannot write " + library + ": " + ec.message());
  ++progress.done;
  finish(true);
}

}  // namespace gatcha
