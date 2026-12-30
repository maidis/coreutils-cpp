// dir — list directory contents (GNU equivalent of `ls -C -b`, sharing coreutils::ls_engine).
#include "coreutils/ls_engine.hpp"

int main(int argc, char* argv[]) {
    return coreutils::ls_engine::run(argc, argv, coreutils::ls_engine::Mode::Dir);
}
