#pragma once

#include <clingo/input/program.hh>

#include <clingo/ast.h>

struct clingo_program {
    explicit clingo_program(clingo_lib_t *lib) : lib{lib} {}

    clingo_lib_t *lib;
    CppClingo::Input::UnprocessedProgram program;
};
