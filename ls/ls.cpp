// ls — list directory contents (delegates to shared coreutils::ls_engine).
#include "coreutils/ls_engine.hpp"

int main(int argc, char* argv[]) {
    return coreutils::ls_engine::run(argc, argv, coreutils::ls_engine::Mode::Ls);
}
