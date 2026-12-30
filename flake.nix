{
  description = "coreutils-cpp: All 107 GNU Core Utilities 9.x reimplemented in Modern C++26";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";
    flake-utils.url = "github:numtide/flake-utils";
  };

  outputs = { self, nixpkgs, flake-utils }:
    flake-utils.lib.eachDefaultSystem (system:
      let
        pkgs = nixpkgs.legacyPackages.${system};
        stdenv = if pkgs.stdenv.isLinux then pkgs.gcc15Stdenv else pkgs.stdenv;
      in {
        packages.default = stdenv.mkDerivation {
          pname = "coreutils-cpp";
          version = "2.1.0";
          src = self;

          nativeBuildInputs = [ pkgs.cmake pkgs.ninja pkgs.python3 ];

          cmakeFlags = [
            "-DCMAKE_BUILD_TYPE=Release"
            "-DCOREUTILS_USE_BOOST=OFF"
            "-DCOREUTILS_MULTICALL=ON"
            "-DCOREUTILS_BUILD_TESTS=OFF"
          ];

          meta = with pkgs.lib; {
            description = "All 107 GNU Core Utilities 9.x reimplemented in Modern C++26";
            homepage = "https://github.com/maidis/coreutils-cpp";
            license = licenses.boost;
            platforms = platforms.unix;
            mainProgram = "coreutils";
          };
        };

        apps.default = flake-utils.lib.mkApp {
          drv = self.packages.${system}.default;
          name = "coreutils";
        };
      });
}
