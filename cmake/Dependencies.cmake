# Third-party dependencies: the single place where every downloaded dependency
# and its exact version is declared (ADR-0002, ADR-0005). Code kept in the
# repository itself lives in third_party/.
#
# FetchContent_Declare only records WHERE to get a dependency. Nothing is
# downloaded until a CMakeLists.txt that needs it calls
# FetchContent_MakeAvailable(<name>), so unused dependencies cost nothing.
#
# Each dependency is pinned by a release tarball URL plus its SHA256 hash: if
# the downloaded bytes ever differ from what we reviewed, the build fails.
#
# To update a dependency: change the URL, download the new tarball, compute its
# hash (for example `cmake -E sha256sum <file>`), update URL_HASH, rebuild and
# run the tests, and update the version in this comment table and in
# THIRD_PARTY_NOTICES.txt. A new dependency also needs its license text there
# (tools/check-notices.cmake fails in CI otherwise; ADR-0005).
#
#   Dependency | Version        | Used by
#   -----------|----------------|--------
#   Catch2     | 3.16.1         | tests/
#   SDL3       | 3.4.20         | engine/platform/
#   Dear ImGui | 1.93.1-docking | engine/debug_ui/
#   yyjson     | 0.13.0         | engine/data/

include(FetchContent)

FetchContent_Declare(Catch2
    URL      https://github.com/catchorg/Catch2/archive/refs/tags/v3.16.1.tar.gz
    URL_HASH SHA256=d16bd1b8b2364918bd472cb216394acb93bde6784890df0d91bccfb3f28d777d
    # FALSE: the extracted files get the time of extraction, not the dates stored in
    # the archive, so changing the URL always rebuilds the dependency (with TRUE, an
    # older archive date can leave stale object files in an existing build folder).
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE
    # Treat its headers as system headers: our strict warnings are not reported
    # for code we do not own.
    SYSTEM
)

# SDL3: windows, input, audio and more, on every platform. Written in C.
FetchContent_Declare(SDL3
    URL      https://github.com/libsdl-org/SDL/releases/download/release-3.4.20/SDL3-3.4.20.tar.gz
    URL_HASH SHA256=f3bb06f55bed9557227a700af2ea62e49497ebdf58037732a731a5fb3ef8581f
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE
    SYSTEM
)

# Dear ImGui: immediate-mode UI (carcosa ADR-0013), from its docking branch, where panels
# dock together like an IDE (ADR-0011). It has no CMake build of its own;
# engine/debug_ui/CMakeLists.txt defines the engine_imgui target.
FetchContent_Declare(imgui
    URL      https://github.com/ocornut/imgui/archive/refs/tags/v1.93.1-docking.tar.gz
    URL_HASH SHA256=055a0b9023905e7ad9c0852706a7b19ca4cc8a34e56f4b25732edb9d8efda961
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE
    SYSTEM
)

# yyjson: JSON reading and writing, written in C, no exceptions (carcosa ADR-0014).
# engine/data/CMakeLists.txt sets its build options before making it available.
FetchContent_Declare(yyjson
    URL      https://github.com/ibireme/yyjson/archive/refs/tags/0.13.0.tar.gz
    URL_HASH SHA256=34e0f62a2bc11ab20d601e8ca1cc2b2079503aa45119a19133d89d19b94a0fae
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE
    SYSTEM
)
