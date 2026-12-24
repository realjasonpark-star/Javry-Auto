#!/usr/bin/env bash
# Builds Javry Auto (macOS Universal: arm64 + x86_64) as VST3 + AU (.component)
# on macOS / GitHub Actions and packs both bundles into
# dist/Javry_Auto_VST3_AU_macOS_Universal.zip
#
# Same JUCE version / options as ci/build_windows.ps1 (JUCE 8.0.4 via CMake FetchContent, C++20, Release).
# Requirements (GitHub-hosted macos-latest runner has all of them): Xcode Command Line Tools (clang++),
# CMake 3.22+, git (FetchContent), and the bundle tools codesign / lipo / ditto.
set -euo pipefail

cd "${GITHUB_WORKSPACE:-$(cd "$(dirname "$0")/.." && pwd)}"

PLUGIN_NAME="Javry Auto"
TARGET_VST3="Javry_Auto_VST3"
TARGET_AU="Javry_Auto_AU"
TEST_TARGET="JavryAutoDspTest"
TEST_OPTION="JAVRY_AUTO_BUILD_TESTS"
ARTIFACT="Javry_Auto_VST3_AU_macOS_Universal"
BUILD_DIR="build-macos"
OSX_DEPLOYMENT_TARGET="11.0"
REQUIRED_ARCHS="arm64 x86_64"

echo "=== Toolchain diagnostics ==="
uname -a
sw_vers 2>/dev/null || true
xcode-select -p 2>/dev/null || true
clang++ --version | sed -n '1p'
cmake --version | sed -n '1p'
git --version

if [[ "$(uname -s)" != "Darwin" ]]; then
    echo "ERROR: ci/build_macos.sh must be run on macOS (codesign / lipo / ditto are required)." >&2
    exit 1
fi

# Verifies that a Mach-O binary contains both arm64 and x86_64 slices.
check_universal() {
    local bin="$1"
    echo "Binary: ${bin}"
    file "${bin}"
    lipo -info "${bin}"
    local archs
    archs="$(lipo -archs "${bin}")"
    echo "lipo -archs: ${archs}"
    for arch in ${REQUIRED_ARCHS}; do
        if [[ " ${archs} " != *" ${arch} "* ]]; then
            echo "ERROR: ${bin} is missing the ${arch} slice." >&2
            exit 1
        fi
    done
    echo "Universal Binary check: OK (${REQUIRED_ARCHS})"
}

# Ad-hoc signs one bundle, verifies the signature and checks its main binary.
sign_and_verify_bundle() {
    local kind="$1"
    local bundle="$2"
    echo "=== ${kind}: ${bundle} ==="
    find "${bundle}" -type f | sort | while IFS= read -r f; do
        printf '  %12s  %s\n' "$(wc -c < "${f}" | tr -d ' ')" "${f#${bundle}/}"
    done

    codesign --force --deep --sign - "${bundle}"
    codesign --verify --deep --strict --verbose=2 "${bundle}"
    echo "codesign verify (${kind}): OK"

    local bin="${bundle}/Contents/MacOS/${PLUGIN_NAME}"
    if [[ ! -f "${bin}" ]]; then
        bin="$(find "${bundle}/Contents/MacOS" -type f -perm -111 | sort | sed -n '1p')"
    fi
    if [[ -z "${bin}" || ! -f "${bin}" ]]; then
        echo "ERROR: ${kind} binary not found inside ${bundle}." >&2
        exit 1
    fi
    check_universal "${bin}"
}

echo "=== Configure (Universal: arm64 + x86_64, macOS ${OSX_DEPLOYMENT_TARGET}+, Release) ==="
cmake -S . -B "${BUILD_DIR}" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET="${OSX_DEPLOYMENT_TARGET}" \
    -D"${TEST_OPTION}=ON"

echo "=== Build ${TARGET_VST3} + ${TARGET_AU} ==="
cmake --build "${BUILD_DIR}" --config Release --target "${TARGET_VST3}" --parallel
cmake --build "${BUILD_DIR}" --config Release --target "${TARGET_AU}" --parallel

echo "=== DSP numeric verification (${TEST_TARGET}) ==="
cmake --build "${BUILD_DIR}" --config Release --target "${TEST_TARGET}" --parallel
TEST_BIN="$(find "${BUILD_DIR}" -type f -name "${TEST_TARGET}" | sort | sed -n '1p')"
if [[ -z "${TEST_BIN}" || ! -x "${TEST_BIN}" ]]; then
    echo "ERROR: ${TEST_TARGET} binary was not produced by the build." >&2
    exit 1
fi
check_universal "${TEST_BIN}"
# Runs the native slice of the Universal test binary (arm64 on Apple Silicon, x86_64 on Intel).
ctest --test-dir "${BUILD_DIR}" -C Release -R "^${TEST_TARGET}$" --output-on-failure

echo "=== Locate ${PLUGIN_NAME}.vst3 / ${PLUGIN_NAME}.component ==="
VST3_DIR="$(find "${BUILD_DIR}" -type d -name "${PLUGIN_NAME}.vst3" | sort | sed -n '1p')"
AU_DIR="$(find "${BUILD_DIR}" -type d -name "${PLUGIN_NAME}.component" | sort | sed -n '1p')"
if [[ -z "${VST3_DIR}" ]]; then
    echo "ERROR: ${PLUGIN_NAME}.vst3 was not produced by the build." >&2
    exit 1
fi
if [[ -z "${AU_DIR}" ]]; then
    echo "ERROR: ${PLUGIN_NAME}.component was not produced by the build." >&2
    exit 1
fi

sign_and_verify_bundle "VST3" "${VST3_DIR}"
sign_and_verify_bundle "AU" "${AU_DIR}"

echo "=== Package zip (VST3 + AU, bundle structure kept) ==="
STAGE_PARENT="${BUILD_DIR}/package"
STAGE_DIR="${STAGE_PARENT}/${ARTIFACT}"
rm -rf "${STAGE_PARENT}"
mkdir -p "${STAGE_DIR}"
cp -R "${VST3_DIR}" "${STAGE_DIR}/"
cp -R "${AU_DIR}" "${STAGE_DIR}/"
codesign --verify --deep --strict "${STAGE_DIR}/${PLUGIN_NAME}.vst3"
codesign --verify --deep --strict "${STAGE_DIR}/${PLUGIN_NAME}.component"
echo "staged copies codesign verify: OK"

mkdir -p dist
ZIP="dist/${ARTIFACT}.zip"
rm -f "${ZIP}"
ditto -c -k --keepParent "${STAGE_DIR}" "${ZIP}"
rm -rf "${STAGE_PARENT}"

ls -lh "${ZIP}"
shasum -a 256 "${ZIP}"
unzip -l "${ZIP}" | sed -n '1,25p'
echo "=== Done: ${ZIP} ==="
