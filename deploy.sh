#!/bin/bash
set -e
cd /Users/marksutherland/Downloads/NeoDS_src
make
cp -f NeoDS.nds /Users/marksutherland/Downloads/neods_work/NeoDS.nds
echo "Deployed fresh NeoDS.nds -> /Users/marksutherland/Downloads/neods_work/NeoDS.nds"
