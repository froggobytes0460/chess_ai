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
          clang-tools # clangd, clang-format, clang-tidy
          pre-commit
          cmake-format
          python3
          libtorch-bin # only needed for -Dbuild_trainer=ON
        ];
      };
    };
}
