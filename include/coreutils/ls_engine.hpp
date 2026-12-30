#pragma once

namespace coreutils::ls_engine {

enum class Mode {
    Ls,   ///< Default GNU `ls` (columns if tty, one-per-line otherwise)
    Dir,  ///< GNU `dir` (equivalent to `ls -C -b`)
    Vdir, ///< GNU `vdir` (equivalent to `ls -l -b`)
};

/// Shared entrypoint for `ls`, `dir`, and `vdir`.
int run(int argc, char* argv[], Mode mode);

} // namespace coreutils::ls_engine
