{
  description = "Logos monerod_ui: run and manage a local Monero node.";

  inputs = {
    logos-module-builder.url = "github:logos-co/logos-module-builder";
    monerod_module = {
      url = "github:logos-co/logos-monerod-module";
      inputs.logos-module-builder.follows = "logos-module-builder";
    };
    # contracts/intents.lidl, for the backend's modules().bind_intents(): the
    # file only, so nothing of intents_module is built or bundled.
    logos-intents-module = {
      url = "github:logos-co/logos-intents-module";
      inputs.logos-module-builder.follows = "logos-module-builder";
    };
  };

  outputs = inputs@{ logos-module-builder, logos-intents-module, ... }:
    let
      module = logos-module-builder.lib.mkLogosQmlModule {
        src = ./.;
        configFile = ./metadata.json;
        flakeInputs = inputs;
      };

      # An app whose backend asks for monero.node.configure through
      # intents_module, for tests/intents.mjs. Not shipped.
      requester = logos-module-builder.lib.mkLogosQmlModule {
        src = ./tests/fixtures/node_configure_requester;
        configFile = ./tests/fixtures/node_configure_requester/metadata.json;
        flakeInputs = { inherit logos-module-builder logos-intents-module; };
      };

      # `nix run .#ui-tests` with the requester installed beside the app.
      withRequester = system: apps:
        let pkgs = logos-module-builder.inputs.nixpkgs.legacyPackages.${system};
        in apps // {
          ui-tests = {
            type = "app";
            program = "${pkgs.writeShellScript "monerod-ui-tests" ''
              exec ${apps.ui-tests.program} --module ${requester.packages.${system}.install} "$@"
            ''}";
          };
        };

      # tests/backend: MonerodBackend itself against fakes of the SDK the builder generates:
      # deliver(), with intents_module failing or refusing the answer, the unload waiting for the
      # answers and starting nothing new, and the settings reads.
      backendTests = system:
        let pkgs = logos-module-builder.inputs.nixpkgs.legacyPackages.${system};
        in pkgs.stdenv.mkDerivation {
          name = "monerod-ui-backend-tests";
          src = ./.;
          nativeBuildInputs = [ pkgs.cmake pkgs.ninja ];
          buildInputs = [ pkgs.qt6.qtbase pkgs.qt6.qtremoteobjects ];
          dontWrapQtApps = true;
          cmakeDir = "../tests/backend";
          doCheck = true;
          checkPhase = "./deliver_test && ./unload_test && ./settings_test";
          installPhase = "touch $out";
        };
    in
    module // {
      apps = builtins.mapAttrs (system: apps:
        if system == "x86_64-windows" || !(apps ? ui-tests) then apps else withRequester system apps)
        module.apps;
      checks = builtins.mapAttrs
        (system: checks: if system == "x86_64-windows" then checks
                         else checks // { backend-tests = backendTests system; })
        module.checks;
    };
}
