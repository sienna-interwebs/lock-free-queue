{pkgs ? import  <nixpkgs> {}}:


(pkgs.mkShell.override { stdenv = pkgs.clangStdenv; }) {

    packages = with pkgs; [cmake gbenchmark gdb perf ]; 

}

