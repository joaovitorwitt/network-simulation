#include <netsim/design/document.hpp>
#include <netsim/network_config.hpp>
#include <netsim/pcap.hpp>
#include <netsim/result.hpp>
#include <netsim/sim_time.hpp>
#include <netsim/simulation.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "canvas_view.hpp"
#include "document_file.hpp"
#include "run_session.hpp"

using netsim::DeviceId;
using netsim::LinkId;
using netsim::Problem;
using netsim::Result;
using netsim::designer::DocumentFile;
using netsim::designer::FileAction;
using netsim::designer::NextStep;
using netsim::designer::UnsavedAnswer;
namespace design = netsim::design;
namespace designer = netsim::designer;

namespace {

// PC-1 (device 1) and PC-2 (device 2), joined by link 1.
design::Document two_hosts() {
    design::Document doc;
    const DeviceId pc1 = design::add_host(doc, {0.0f, 0.0f});
    const DeviceId pc2 = design::add_host(doc, {200.0f, 0.0f});
    static_cast<void>(design::connect(doc, pc1, pc2));
    return doc;
}

// A file in the system's temporary folder, deleted when the test ends.
struct TempFile {
    std::filesystem::path path;

    explicit TempFile(const char* name) : path{std::filesystem::temp_directory_path() / name} {
        std::filesystem::remove(path);
    }
    ~TempFile() {
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
    }
    TempFile(const TempFile&) = delete;
    TempFile& operator=(const TempFile&) = delete;
    TempFile(TempFile&&) = delete;
    TempFile& operator=(TempFile&&) = delete;

    [[nodiscard]] std::string text() const { return path.string(); }
};

} // namespace

TEST_CASE("a new design has nothing to save", "[designer][file]") {
    const design::Document doc;
    const DocumentFile file;
    CHECK_FALSE(designer::has_unsaved_changes(doc, file));
    CHECK(file.path.empty());
}

TEST_CASE("an edit is an unsaved change until the design is saved", "[designer][file]") {
    design::Document doc;
    DocumentFile file;

    static_cast<void>(design::add_host(doc, {0.0f, 0.0f}));
    CHECK(designer::has_unsaved_changes(doc, file));

    designer::mark_saved(file, doc, "lab.json");
    CHECK_FALSE(designer::has_unsaved_changes(doc, file));
    CHECK(file.path == "lab.json");

    REQUIRE(design::move_device(doc, DeviceId{1}, {40.0f, 0.0f}));
    CHECK(designer::has_unsaved_changes(doc, file));
}

TEST_CASE("an edit put back leaves nothing to save", "[designer][file]") {
    design::Document doc = two_hosts();
    DocumentFile file;
    designer::mark_saved(file, doc, "lab.json");

    REQUIRE(design::rename_device(doc, DeviceId{1}, "Server"));
    CHECK(designer::has_unsaved_changes(doc, file));
    REQUIRE(design::rename_device(doc, DeviceId{1}, "PC-1"));
    CHECK_FALSE(designer::has_unsaved_changes(doc, file));
}

TEST_CASE("a host added and deleted is still a change", "[designer][file]") {
    // The next free id moved on, so the file would not be the same.
    design::Document doc = two_hosts();
    DocumentFile file;
    designer::mark_saved(file, doc, "lab.json");

    const DeviceId added = design::add_host(doc, {0.0f, 100.0f});
    REQUIRE(design::remove_device(doc, added));
    CHECK(doc.network == file.saved.network);
    CHECK(designer::has_unsaved_changes(doc, file));
}

TEST_CASE("the question is asked only when there are changes", "[designer][file]") {
    CHECK(designer::step_on_request(false) == NextStep::Proceed);
    CHECK(designer::step_on_request(true) == NextStep::Ask);
}

TEST_CASE("each answer to the question", "[designer][file]") {
    SECTION("Save writes the file the design came from") {
        CHECK(designer::step_on_answer(UnsavedAnswer::Save, true) == NextStep::Save);
    }
    SECTION("Save asks for a name when the design has no file") {
        CHECK(designer::step_on_answer(UnsavedAnswer::Save, false) == NextStep::SaveAs);
    }
    SECTION("Discard goes on without saving") {
        CHECK(designer::step_on_answer(UnsavedAnswer::Discard, true) == NextStep::Proceed);
        CHECK(designer::step_on_answer(UnsavedAnswer::Discard, false) == NextStep::Proceed);
    }
    SECTION("Cancel changes nothing") {
        CHECK(designer::step_on_answer(UnsavedAnswer::Cancel, true) == NextStep::Stop);
        CHECK(designer::step_on_answer(UnsavedAnswer::Cancel, false) == NextStep::Stop);
    }
}

TEST_CASE("the question names the file and the action", "[designer][file]") {
    DocumentFile file;
    CHECK(designer::unsaved_question(file, FileAction::Exit) ==
          "Save the changes to Untitled before exiting?");
    file.path = "/home/ana/lab.json";
    CHECK(designer::unsaved_question(file, FileAction::Open) ==
          "Save the changes to lab.json before opening another design?");
    CHECK(designer::unsaved_question(file, FileAction::New) ==
          "Save the changes to lab.json before starting a new design?");
    CHECK(designer::unsaved_question(file, FileAction::OpenExample) ==
          "Save the changes to lab.json before opening an example?");
}

TEST_CASE("the extension is added when the name has none", "[designer][file]") {
    CHECK(designer::with_extension("lab", ".json") == "lab.json");
    CHECK(designer::with_extension("C:\\work\\lab", ".json") == "C:\\work\\lab.json");
    CHECK(designer::with_extension("/home/ana/v1.2/lab", ".json") == "/home/ana/v1.2/lab.json");
    CHECK(designer::with_extension("/home/ana/.lab", ".json") == "/home/ana/.lab.json");

    CHECK(designer::with_extension("lab.json", ".json") == "lab.json");
    CHECK(designer::with_extension("lab.v2.json", ".json") == "lab.v2.json");
    CHECK(designer::with_extension("notes.txt", ".json") == "notes.txt");
    CHECK(designer::with_extension("capture", ".pcap") == "capture.pcap");
}

TEST_CASE("the window title shows the file and the changes", "[designer][file]") {
    DocumentFile file;
    CHECK(designer::window_title(file, false) == "Untitled - netsim designer");
    CHECK(designer::window_title(file, true) == "Untitled* - netsim designer");
    file.path = "C:\\work\\lab.json";
    CHECK(designer::window_title(file, false) == "lab.json - netsim designer");
    CHECK(designer::window_title(file, true) == "lab.json* - netsim designer");
}

TEST_CASE("save then open gives the same design", "[designer][file]") {
    const TempFile file{"netsim_designer_save_test.json"};
    const design::Document doc = two_hosts();

    REQUIRE(designer::save_design(doc, file.text()));
    const Result<design::Document> loaded = designer::load_design(file.text());
    REQUIRE(loaded);
    CHECK(loaded.value() == doc);
}

TEST_CASE("a broken file is an error that names it", "[designer][file]") {
    const TempFile file{"netsim_designer_broken_test.json"};
    {
        std::ofstream out{file.path};
        out << R"({"format_version": 1, "devices": [)";
    }
    const Result<design::Document> loaded = designer::load_design(file.text());
    REQUIRE(!loaded);
    CHECK(loaded.error().message.starts_with("netsim_designer_broken_test.json"));
}

TEST_CASE("a missing file is an error", "[designer][file]") {
    const TempFile file{"netsim_designer_missing_test.json"};
    const Result<design::Document> loaded = designer::load_design(file.text());
    REQUIRE(!loaded);
    CHECK(loaded.error().message.find("netsim_designer_missing_test.json") != std::string::npos);
}

TEST_CASE("a capture holds the frames of every link or of one", "[designer][file]") {
    std::vector<Problem> problems;
    std::optional<designer::RunSession> started = designer::start_run(two_hosts(), problems);
    REQUIRE(started.has_value());
    // value_or keeps clang-tidy sure the optional is checked; REQUIRE stops
    // the test before the fallback could be used.
    designer::RunSession run = std::move(started).value_or(designer::RunSession{});
    REQUIRE(designer::send_test_frame(run, DeviceId{1}, DeviceId{2}));
    REQUIRE(designer::step_run(run)); // the frame starts
    const std::span<const netsim::Transmission> record = netsim::transmissions(run.simulation);

    const std::vector<std::uint8_t> all = designer::capture_file(record, std::nullopt);
    const std::vector<std::uint8_t> link1 = designer::capture_file(record, LinkId{1});
    const std::vector<std::uint8_t> other = designer::capture_file(record, LinkId{2});

    const Result<netsim::PcapCapture> all_read = netsim::read_pcap(all);
    const Result<netsim::PcapCapture> link1_read = netsim::read_pcap(link1);
    const Result<netsim::PcapCapture> other_read = netsim::read_pcap(other);
    REQUIRE(all_read);
    REQUIRE(link1_read);
    REQUIRE(other_read);
    CHECK(all_read.value().records.size() == 1);
    CHECK(link1_read.value().records.size() == 1);
    CHECK(other_read.value().records.empty());
}

TEST_CASE("an interface capture holds only the frames that interface has seen",
          "[designer][file]") {
    std::vector<Problem> problems;
    std::optional<designer::RunSession> started = designer::start_run(two_hosts(), problems);
    REQUIRE(started.has_value());
    designer::RunSession run = std::move(started).value_or(designer::RunSession{});
    REQUIRE(designer::send_test_frame(run, DeviceId{1}, DeviceId{2}));
    REQUIRE(designer::step_run(run)); // the frame starts: PC-1 has sent it

    const auto records_seen_by = [&run](std::uint32_t device) {
        const std::vector<std::uint8_t> bytes =
            designer::interface_capture_file(run.simulation, {DeviceId{device}, 0});
        const Result<netsim::PcapCapture> read = netsim::read_pcap(bytes);
        return read ? read.value().records.size() : std::size_t{99};
    };
    CHECK(records_seen_by(1) == 1);
    CHECK(records_seen_by(2) == 0); // still on the cable

    netsim::advance_until(run.simulation, netsim::Second, 1'000);
    CHECK(records_seen_by(1) == 1);
    CHECK(records_seen_by(2) == 1);
}

TEST_CASE("the interfaces to capture on, and the one proposed", "[designer][file]") {
    design::Document doc = two_hosts();
    const DeviceId sw = design::add_switch(doc, {100.0f, 100.0f});
    const netsim::LinkEndpoint pc1_eth0{DeviceId{1}, 0};
    const netsim::LinkEndpoint pc2_eth0{DeviceId{2}, 0};

    const std::vector<netsim::LinkEndpoint> ends = designer::capture_interfaces(doc);
    REQUIRE(ends.size() == 2 + design::SwitchDefaultPortCount);
    CHECK(ends[0] == pc1_eth0);
    CHECK(ends[1] == pc2_eth0);
    CHECK(ends[2] == netsim::LinkEndpoint{sw, 0});

    CHECK(designer::interface_label(doc, pc1_eth0) == "PC-1 eth0");
    CHECK(designer::interface_label(doc, {sw, 4}) == "SW-1 port5 (no cable)");
    CHECK(designer::interface_capture_name(doc, pc1_eth0) == "PC-1-eth0.pcap");
    REQUIRE(design::rename_device(doc, DeviceId{2}, "lab A/B"));
    CHECK(designer::interface_capture_name(doc, pc2_eth0) == "lab-A-B-eth0.pcap");

    using designer::default_capture_interface;
    CHECK(default_capture_interface(doc, designer::Item{}) == pc1_eth0);
    CHECK(default_capture_interface(doc, designer::link_item(LinkId{1})) == pc1_eth0);
    CHECK(default_capture_interface(doc, designer::device_item(DeviceId{2})) == pc2_eth0);
    // A switch: its first port with a cable, or its first port.
    CHECK(default_capture_interface(doc, designer::device_item(sw)) == netsim::LinkEndpoint{sw, 0});
    const DeviceId pc3 = design::add_host(doc, {300.0f, 100.0f});
    REQUIRE(design::connect(doc, netsim::LinkEndpoint{pc3, 0}, netsim::LinkEndpoint{sw, 2}));
    CHECK(default_capture_interface(doc, designer::device_item(sw)) == netsim::LinkEndpoint{sw, 2});

    CHECK(!default_capture_interface(design::Document{}, designer::Item{}).has_value());
}

TEST_CASE("a capture is written to a file", "[designer][file]") {
    const TempFile file{"netsim_designer_capture_test.pcap"};
    const std::vector<std::uint8_t> bytes = designer::capture_file({}, std::nullopt);
    REQUIRE(designer::write_capture(file.text(), bytes));
    CHECK(std::filesystem::file_size(file.path) == netsim::PcapFileHeaderSize);
}
