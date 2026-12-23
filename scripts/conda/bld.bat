cmake -S . -B build -G Ninja ^
    -DCMAKE_CXX_COMPILER="%CXX%" ^
    -DCMAKE_C_COMPILER="%CC%" ^
    -DCMAKE_BUILD_TYPE=Release ^
    -DCLINGO_MANAGE_RPATH=OFF ^
    -DCLINGO_LOAD_PYTHON=ON ^
    -DCLINGO_BUILD_TESTS=ON ^
    -DCMAKE_INSTALL_PREFIX="%LIBRARY_PREFIX%" ^
    -DCMAKE_INSTALL_LIBDIR="lib" ^
    -DPYCLINGO_INSTALL_DIR="%SP_DIR%" ^
    -DPython_FIND_STRATEGY="LOCATION" ^
    -DPython_ROOT_DIR="%PREFIX%" ^
    -DPython_EXECUTABLE="%PYTHON%" || exit /b 1

cmake --build build || exit /b 1
ctest --output-on-failure --test-dir build || exit /b 1
cmake --build build --target install || exit /b 1

cmake -S scripts/conda/test_app -B build/test_app -G Ninja ^
    -DCMAKE_C_COMPILER="%CC%" ^
    -DCMAKE_BUILD_TYPE=Release ^
    -DCMAKE_PREFIX_PATH="%LIBRARY_PREFIX%" || exit /b 1
cmake --build build/test_app || exit /b 1
ctest --output-on-failure --test-dir build/test_app || exit /b 1
