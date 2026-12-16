{
  description = "chess_ai dev environment";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { nixpkgs, ... }:
    let
      pkgs = nixpkgs.legacyPackages.x86_64-linux;
    in
    {
      devShells.x86_64-linux.default = pkgs.mkShell {
        packages = with pkgs; [
          gcc
          cmake
          ninja
          gdb
          # Versions match .pre-commit-config.yaml: clang-format 23 (listed
          # first, so it shadows 22's), clangd + clang-tidy 22.
          (writeShellScriptBin "clang-format" ''
            exec ${llvmPackages_23.clang-tools}/bin/clang-format "$@"
          '')
          llvmPackages_22.clang-tools
          pre-commit
          cmake-format
          python3
          fastchess # scripts/sprt.sh
          libtorch-bin # only needed for -Dbuild_trainer=ON
        ];

        # Let the gcc wrapper keep -march=native (release/profile presets).
        NIX_ENFORCE_NO_NATIVE = 0;
      };
    };
}
