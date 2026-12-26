{pkgs ? import  <nixpkgs> {}}:


pkgs.mkShell{

    packages = with pkgs; [clang cmake gbenchmark gdb]; 

}


