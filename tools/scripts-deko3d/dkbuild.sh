cd /mnt/c/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch
export DEVKITPRO=/opt/devkitpro
out=private/switch-runtime
pkg-config --libs sdl2 2>/dev/null || PKG_CONFIG_PATH=/opt/devkitpro/portlibs/switch/lib/pkgconfig /opt/devkitpro/portlibs/switch/bin/aarch64-none-elf-pkg-config --libs sdl2
cmake -S switch-runtime -B $out/build -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake -DCMAKE_BUILD_TYPE=Release > $out/configure-dk.log 2>&1 || tail -20 $out/configure-dk.log
cmake --build $out/build --target lostkingdoms2-deko3d_nro -j4 > $out/build-dk.log 2>&1; echo "exit=$?"
grep -E "error|multiple definition|undefined reference" $out/build-dk.log | sort | uniq | head -40
ls -la $out/lostkingdoms2-deko3d.nro 2>/dev/null
