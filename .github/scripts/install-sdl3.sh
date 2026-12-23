#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -ne 1 ] || [ -z "$1" ]; then
    echo "Usage: $0 <install-prefix>" >&2
    exit 1
fi

install_prefix=$1
build_root="${RUNNER_TEMP:-/tmp}/open-exile-sdl3-build"
mkdir -p "$install_prefix" "$build_root"
# Keep builds under build/: a sibling source-name prefix breaks CMake 4.5
# source_group TREE checks, while SDL's sdl_source_group uses string prefixes.

fetch_source() {
    repo=$1
    tag=$2
    directory=$3
    source_dir="$build_root/$directory"

    rm -rf "$source_dir"
    git clone --depth 1 --branch "$tag" "https://github.com/libsdl-org/$repo.git" "$source_dir"

    case "$repo" in
        SDL_image)
            submodules=(external/libpng external/zlib)
            required_files=(external/libpng/CMakeLists.txt external/zlib/CMakeLists.txt)
            ;;
        SDL_ttf)
            submodules=(external/freetype external/harfbuzz)
            required_files=(external/freetype/CMakeLists.txt external/harfbuzz/CMakeLists.txt)
            ;;
        SDL)
            submodules=()
            required_files=()
            ;;
        *)
            echo "No vendored submodule configuration for $repo" >&2
            return 1
            ;;
    esac

    if [ "${#submodules[@]}" -gt 0 ]; then
        if ! git -C "$source_dir" submodule update --init --depth 1 "${submodules[@]}"; then
            git -C "$source_dir" submodule update --init "${submodules[@]}"
        fi
    fi

    if [ "${#required_files[@]}" -gt 0 ]; then
        for required_file in "${required_files[@]}"; do
            if [ ! -f "$source_dir/$required_file" ]; then
                echo "Missing vendored dependency: $source_dir/$required_file" >&2
                return 1
            fi
        done
    fi
}

build_and_install() {
    source_dir=$1
    build_dir=$2
    shift 2

    cmake -S "$source_dir" -B "$build_dir" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$install_prefix" \
        -DCMAKE_PREFIX_PATH="$install_prefix" \
        "$@"
    cmake --build "$build_dir" --parallel
    cmake --install "$build_dir"
}

fetch_source SDL release-3.4.20 SDL
fetch_source SDL_image release-3.4.8 SDL_image
fetch_source SDL_ttf release-3.2.2 SDL_ttf

# Static libraries and vendored dependencies avoid host package-manager differences.
build_and_install "$build_root/SDL" "$build_root/build/SDL" \
    -DBUILD_SHARED_LIBS=OFF \
    -DSDL_SHARED=OFF \
    -DSDL_STATIC=ON \
    -DSDL_TEST_LIBRARY=OFF \
    -DSDL_TESTS=OFF \
    -DSDL_EXAMPLES=OFF \
    -DSDL_INSTALL_TESTS=OFF \
    -DSDL_INSTALL_DOCS=OFF

build_and_install "$build_root/SDL_image" "$build_root/build/SDL_image" \
    -DBUILD_SHARED_LIBS=OFF \
    -DSDLIMAGE_SAMPLES=OFF \
    -DSDLIMAGE_TESTS=OFF \
    -DSDLIMAGE_INSTALL_MAN=OFF \
    -DSDLIMAGE_VENDORED=ON \
    -DSDLIMAGE_AVIF=OFF \
    -DSDLIMAGE_JXL=OFF \
    -DSDLIMAGE_TIF=OFF \
    -DSDLIMAGE_WEBP=OFF \
    -DSDLIMAGE_PNG=ON \
    -DSDLIMAGE_SVG=ON \
    -DSDLIMAGE_JPG=ON

build_and_install "$build_root/SDL_ttf" "$build_root/build/SDL_ttf" \
    -DBUILD_SHARED_LIBS=OFF \
    -DSDLTTF_SAMPLES=OFF \
    -DSDLTTF_INSTALL_MAN=OFF \
    -DSDLTTF_VENDORED=ON \
    -DSDLTTF_PLUTOSVG=OFF
