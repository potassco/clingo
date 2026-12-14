#pragma once

#include <clingo/core/logger.hh>
#include <clingo/input/program.hh>

#include <clingo/ast.h>

#include <memory>

struct clingo_program {
    clingo_program(clingo_lib_t *lib, std::unique_ptr<CppClingo::Logger> log) : lib{lib}, log{std::move(log)} {}

    clingo_lib_t *lib;
    std::unique_ptr<CppClingo::Logger> log;
    CppClingo::Input::UnprocessedProgram program;
};
