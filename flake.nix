{
  description = "Zero-dependency C++20 native Git workspace with Time-Travel Undo, Stacked Branches, and Multi-Worktree Conflict Radar";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";
    flake-utils.url = "github:numtide/flake-utils";
  };

  outputs = { self, nixpkgs, flake-utils }:
    flake-utils.lib.eachDefaultSystem (system:
      let
        pkgs = nixpkgs.legacyPackages.${system};
      in {
        packages.default = pkgs.stdenv.mkDerivation {
          pname = "gitcraft";
          version = "0.4.0";
          src = ./.;
          nativeBuildInputs = [ pkgs.cmake pkgs.ninja ];
          buildInputs = [ pkgs.git ];
          cmakeFlags = [ "-DCMAKE_BUILD_TYPE=Release" ];
          meta = with pkgs.lib; {
            description = "Zero-dependency C++20 native Git TUI & workspace";
            license = licenses.mit;
            platforms = platforms.unix;
          };
        };
      });
}
