cmake_minimum_required(VERSION 3.30)
project(MovingCube LANGUAGES CXX)

# This file is yours; CNA Studio does not write to it again. Every .cpp file under Source is built.
#
#   cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=<CnaGameplay SDK>
#   cmake --build build
#   cmake --install build --prefix dist --strip   # a directory that runs on its own

find_package(CnaGameplay 0.1 REQUIRED CONFIG)

cna_gameplay_add_game(MovingCube)
