# Contributing to Clingo

Thanks for taking the time to contribute! Bug reports, questions, ideas, and
code are all welcome.

This guide is for clingo 6, which is developed on the `wip-20` branch. For
clingo 5, please see the [guide][clingo5] on the `wip` branch.

## Asking Questions

Our [documentation][support] is a good place to start. If it does not answer
your question, open an [issue][issues] or write to our [mailing list][list].
Example code showing what you are trying to do helps us to give a good answer.

## Reporting Bugs

If something looks wrong, please open an [issue][issues], even if you do not
know the cause or are not sure that it is a bug. Tell us

- what you ran, including the program and the command line or script,
- what happened and what you expected instead, and
- which version (`clingo --version`) and operating system you used.

A small example helps a lot, but do not let a missing one stop you. There is no
need to include an analysis. If you add one made by an AI tool, please say so
and keep it separate from what you observed yourself.

### Findings from Tools

Reports from sanitizers, fuzzers, static analyzers, or AI reviews are welcome,
too. Please

- collect related findings in one issue instead of opening one for each,
- tell us how to reproduce them,
- point out the ones that cause a crash or a wrong result, and
- wait for our reply before opening a series of pull requests.

## Suggesting Enhancements

Ideas are best started as a [discussion][discussions]. Describe the problem you
want to solve, how you would like to solve it, and which alternatives you
tried.

## Contributing Code

Please open an issue before working on larger changes, so that we can agree on
the direction first. Small fixes can go straight into a pull request against the
`wip-20` branch.

- Keep each pull request to one topic and explain why the change is needed.
- Add tests for new features and fixed bugs.
- Follow the [style guide](STYLE.md). Running `pre-commit run` formats and
  checks your staged changes.
- Make sure that the tests succeed:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DCLINGO_BUILD_TESTS=On
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
```

See the [README](README.md) for the build requirements. The commands assume that
the submodules are checked out (`git submodule update --init --recursive`). If
Python is found, the tests also need pytest 8 or newer; the easiest way to get
it is to install it into an activated virtual environment.

If you get stuck with any of this, open the pull request anyway and ask. We are
happy to help.

### Use of AI Tools

We use AI tools to develop clingo, and you are welcome to use them, too. Please
mention in your pull request which tools you used and for what. Simple
autocompletion does not need to be mentioned.

Please make sure that you understand and have tested your changes, and that you
can answer questions about them yourself.

### Reviews

We are a small team, so a review can take a while. If a contribution does not
fit or is too large for us to review, we may close it, but we will tell you why.

### Legal Notice

By contributing to this project, you confirm that you have the necessary rights
to the content you contribute, including any content created with the help of AI
tools, and that it may be provided under the [project license](LICENSE.md).

[clingo5]: https://github.com/potassco/clingo/blob/wip/CONTRIBUTING.md
[discussions]: https://github.com/potassco/clingo/discussions
[issues]: https://github.com/potassco/clingo/issues
[list]: https://sourceforge.net/projects/potassco/lists/potassco-users
[support]: https://potassco.org/support
