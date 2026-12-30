class CoreutilsCpp < Formula
  desc "All 107 GNU Core Utilities 9.x reimplemented in Modern C++26"
  homepage "https://github.com/maidis/coreutils-cpp"
  url "https://github.com/maidis/coreutils-cpp/archive/refs/tags/v2.1.0.tar.gz"
  license "BSL-1.0"
  head "https://github.com/maidis/coreutils-cpp.git", branch: "main"

  depends_on "cmake" => :build
  depends_on "python@3" => :build

  def install
    system "cmake", "-S", ".", "-B", "build",
           "-DCMAKE_BUILD_TYPE=Release",
           "-DCOREUTILS_USE_BOOST=OFF",
           "-DCOREUTILS_MULTICALL=ON",
           "-DCOREUTILS_INSTALL_PREFIX_G=ON",
           "-DCOREUTILS_BUILD_TESTS=OFF",
           *std_cmake_args
    system "cmake", "--build", "build", "--parallel", ENV.make_jobs
    system "cmake", "--install", "build"

    system "python3", "scripts/gen_manpages.py",
           "--bin-dir", "build/bin",
           "--out-dir", "build/share",
           "--version", version.to_s
    man1.install Dir["build/share/man/man1/*.1"]
    bash_completion.install "build/share/completions/coreutils.bash" => "coreutils-cpp"
    zsh_completion.install "build/share/completions/_coreutils"
    fish_completion.install "build/share/completions/coreutils.fish"
  end

  test do
    assert_match "coreutils-cpp", shell_output("#{bin}/coreutils --version")
    assert_equal "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  -\n",
                 pipe_output("#{bin}/coreutils sha256sum", "abc")
  end
end
