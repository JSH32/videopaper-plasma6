{
  description = "Lightweight video wallpaper plugin for KDE Plasma 6";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";
  };

  outputs = { self, nixpkgs }:
    let
      systems = [ "x86_64-linux" "aarch64-linux" ];
      forAllSystems = f: nixpkgs.lib.genAttrs systems (system: f nixpkgs.legacyPackages.${system});
    in
    {
      packages = forAllSystems (pkgs: {
        default = pkgs.stdenv.mkDerivation {
          pname = "videopaper-plasma6";
          version = "0.2.0";
          src = self;

          nativeBuildInputs = [
            pkgs.cmake
            pkgs.ninja
            pkgs.pkg-config
            pkgs.kdePackages.extra-cmake-modules
            pkgs.kdePackages.qtshadertools
            pkgs.kdePackages.wrapQtAppsHook
          ];

          buildInputs = [
            pkgs.kdePackages.qtbase
            pkgs.kdePackages.qtdeclarative
            pkgs.ffmpeg
          ];

          dontWrapQtApps = true;

          meta = with pkgs.lib; {
            description = "Lightweight video wallpaper plugin for KDE Plasma 6";
            license = licenses.mit;
            platforms = platforms.linux;
          };
        };
      });

      devShells = forAllSystems (pkgs: {
        default = pkgs.mkShell {
          inputsFrom = [ self.packages.${pkgs.system}.default ];
        };
      });
    };
}
