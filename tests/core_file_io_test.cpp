#include "pat/core/file_io.hpp"

#include <doctest/doctest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <vector>

using namespace pat;

namespace {

namespace fs = std::filesystem;

fs::path scratch_dir(const char* name) {
    const fs::path dir = fs::temp_directory_path() / (std::string("patriarch_core_file_io_") + name);
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    return dir;
}

std::vector<std::uint8_t> slurp(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

}  // namespace

TEST_CASE("write_file_atomic: writes, replaces and leaves no temporary file") {
    const fs::path dir = scratch_dir("write");
    const fs::path file = dir / "data.bin";
    const std::vector<std::uint8_t> first{1, 2, 3, 4};
    const std::vector<std::uint8_t> second{9, 8};

    REQUIRE(core::write_file_atomic(file, first).has_value());
    CHECK(slurp(file) == first);
    REQUIRE(core::write_file_atomic(file, second).has_value());
    CHECK(slurp(file) == second);
    REQUIRE(core::write_file_atomic(dir / "empty.bin", {}).has_value());
    CHECK(fs::file_size(dir / "empty.bin") == 0);
    CHECK_FALSE(fs::exists(dir / "data.bin.tmp"));
    fs::remove_all(dir);
}

TEST_CASE("write_file_atomic: reports the failing stage") {
    const fs::path dir = scratch_dir("stages");
    const std::vector<std::uint8_t> bytes{1};

    const auto open_fail = core::write_file_atomic(dir / "no_such_dir" / "f.bin", bytes);
    REQUIRE_FALSE(open_fail.has_value());
    CHECK(open_fail.error().stage == core::FileIoStage::kOpen);

    // The destination is a non-empty directory: the rename fails and the temporary file is removed.
    const fs::path target = dir / "target";
    fs::create_directories(target / "inner");
    const auto rename_fail = core::write_file_atomic(target, bytes);
    REQUIRE_FALSE(rename_fail.has_value());
    CHECK(rename_fail.error().stage == core::FileIoStage::kRename);
    CHECK_FALSE(fs::exists(dir / "target.tmp"));
    fs::remove_all(dir);
}

TEST_CASE("read_file_bytes / read_file_text: whole file, empty file, missing file") {
    const fs::path dir = scratch_dir("read");
    const std::vector<std::uint8_t> payload{0, 1, 2, 13, 10, 255};
    REQUIRE(core::write_file_atomic(dir / "a.bin", payload).has_value());
    REQUIRE(core::write_file_atomic(dir / "empty.bin", {}).has_value());

    const auto bytes = core::read_file_bytes(dir / "a.bin");
    REQUIRE(bytes.has_value());
    CHECK(bytes.value() == payload);  // binary: no newline translation, NUL preserved

    const auto text = core::read_file_text(dir / "a.bin");
    REQUIRE(text.has_value());
    CHECK(text.value() == std::string(payload.begin(), payload.end()));

    CHECK(core::read_file_bytes(dir / "empty.bin").value().empty());
    CHECK(core::read_file_text(dir / "empty.bin").value().empty());

    const auto missing_bytes = core::read_file_bytes(dir / "missing.bin");
    REQUIRE_FALSE(missing_bytes.has_value());
    CHECK(missing_bytes.error().stage == core::FileIoStage::kOpen);
    const auto missing_text = core::read_file_text(dir / "missing.bin");
    REQUIRE_FALSE(missing_text.has_value());
    CHECK(missing_text.error().stage == core::FileIoStage::kOpen);
    fs::remove_all(dir);
}

TEST_CASE("write_file_atomic: keeps the previous file as a backup and honours the verification") {
    const fs::path dir = scratch_dir("backup");
    const fs::path file = dir / "data.bin";
    const fs::path backup = dir / "data.bin.bak";
    const std::vector<std::uint8_t> first{1, 2, 3};
    const std::vector<std::uint8_t> second{4, 5};
    const std::vector<std::uint8_t> third{6};

    core::AtomicWriteOptions options;
    options.backup_path = backup;
    REQUIRE(core::write_file_atomic(file, first, options).has_value());
    CHECK_FALSE(fs::exists(backup));  // nothing to back up yet
    REQUIRE(core::write_file_atomic(file, second, options).has_value());
    CHECK(slurp(file) == second);
    CHECK(slurp(backup) == first);
    REQUIRE(core::write_file_atomic(file, third, options).has_value());
    CHECK(slurp(backup) == second);  // an older backup is replaced

    options.verify = [](const fs::path&) { return false; };
    const auto rejected = core::write_file_atomic(file, first, options);
    REQUIRE_FALSE(rejected.has_value());
    CHECK(rejected.error().stage == core::FileIoStage::kVerify);
    CHECK(slurp(file) == third);  // untouched
    CHECK(slurp(backup) == second);
    CHECK_FALSE(fs::exists(dir / "data.bin.tmp"));
    fs::remove_all(dir);
}

TEST_CASE("write_file_atomic: create-only publication never replaces a competing file or its backup") {
    const fs::path dir = scratch_dir("create_only");
    const fs::path file = dir / "save.bin";
    const std::vector<std::uint8_t> original{1, 2, 3};
    const std::vector<std::uint8_t> competing{9, 8};
    core::AtomicWriteOptions options;
    options.create_only = true;
    options.backup_path = dir / "save.bin.bak";
    REQUIRE(core::write_file_atomic(file, original, options).has_value());
    REQUIRE(core::write_file_atomic(options.backup_path, competing).has_value());
    const auto rejected = core::write_file_atomic(file, competing, options);
    REQUIRE_FALSE(rejected.has_value());
    CHECK(rejected.error().stage == core::FileIoStage::kRename);
    CHECK(slurp(file) == original);
    CHECK(slurp(options.backup_path) == competing);
    CHECK_FALSE(fs::exists(dir / "save.bin.tmp"));
    fs::remove_all(dir);
}
