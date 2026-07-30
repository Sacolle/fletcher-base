{
    description = "Flake para o desenvolvimento do Fletcher-Base";

    inputs = {
        nixpkgs.url = "github:nixos/nixpkgs?ref=nixos-26.05";
        nix-gl-host = {
            url = "github:numtide/nix-gl-host";
            inputs.nixpkgs.follows = "nixpkgs";
        };
        old-nixpkgs.url = "github:nixos/nixpkgs?ref=nixos-24.11";
	flake-utils.url = "github:numtide/flake-utils";
    };
    outputs = { self, nixpkgs, old-nixpkgs, nix-gl-host, flake-utils }: 
    flake-utils.lib.eachSystem [ "x86_64-linux" "aarch64-linux" ] (system:
    let 
        config = { inherit system; config.allowUnfree = true; };
        pkgs = import nixpkgs config;
        old-pkgs = import old-nixpkgs config;

        fletcher = pkgs.callPackage ./fletcher-base.nix {
            stdenv = old-pkgs.gcc12Stdenv;
            CUDAbackend = true; 
            cuda-arquitecture = "native";
            cudaPackages = old-pkgs.cudaPackages_12_2;
        };
        nixglhost = nix-gl-host.defaultPackage.${system};
    in
    {
        packages = {
            default = fletcher;
            inherit fletcher;
        };
        devShells = {
            test = pkgs.mkShell { 
		buildInputs = [ 
		    fletcher  
		    pkgs.gdb 
		    nixglhost 
		    pkgs.cudaPackages_13.nsight_compute
		    pkgs.cudaPackages_13.cuda_sanitizer_api
		    pkgs.cudaPackages_13.cuda_gdb
		]; 
	    };
        };
    });
}
