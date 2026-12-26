// Gatcha Force: starts the version of the game for the chosen text language. Each one is a library with
// its own translated code (gatcha-en, gatcha-ja) and the same runtime. The choice is `text_language` in
// user/settings.ini, which the F1 menu writes before starting the program again; --language overrides it.
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_loadso.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_messagebox.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

int main(int argc, char** argv) {
  const char* b = SDL_GetBasePath();
  const std::string base = b ? b : "";
  std::string language = "en";
  std::string user = base + "user";
  for (int i = 1; i + 1 < argc; ++i)
    if (std::strcmp(argv[i], "--user") == 0)
      user = argv[i + 1];
  {  // closed again at once: the game replaces this file
  std::ifstream settings(std::filesystem::path(reinterpret_cast<const char8_t*>((user + "/settings.ini").c_str())));
  for (std::string line; std::getline(settings, line);)
    if (line.rfind("text_language=", 0) == 0)
      language = line.substr(14, 2);
  }
  for (int i = 1; i + 1 < argc; ++i)
    if (std::strcmp(argv[i], "--language") == 0)
      language = argv[i + 1];
#if defined(_WIN32)
  const std::string extension = ".dll";
#else
  const std::string extension = ".so";
#endif
  SDL_SharedObject* game = SDL_LoadObject((base + "gatcha-" + (language == "ja" ? "ja" : "en") + extension).c_str());
  if (!game)
    game = SDL_LoadObject((base + "gatcha-" + (language == "ja" ? "en" : "ja") + extension).c_str());
  using Main = int (*)(int, char**);
  const Main run = game ? reinterpret_cast<Main>(SDL_LoadFunction(game, "gatcha_main")) : nullptr;
  if (!run) {
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Gotcha Force",
                             (std::string("The game files next to the program are missing or damaged.\n\n") + SDL_GetError()).c_str(),
                             nullptr);
    return 1;
  }
  return run(argc, argv);
}
