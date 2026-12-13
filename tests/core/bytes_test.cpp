#include <netsim/bytes.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

using netsim::ByteReader;
using netsim::ByteWriter;

TEST_CASE("write_u16 puts the most significant byte first", "[bytes]") {
    std::vector<std::uint8_t> out;
    ByteWriter writer{out};

    writer.write_u16(0x0800); // EtherType of IPv4

    REQUIRE(out == std::vector<std::uint8_t>{0x08, 0x00});
}

TEST_CASE("write_u32 puts the most significant byte first", "[bytes]") {
    std::vector<std::uint8_t> out;
    ByteWriter writer{out};

    writer.write_u32(0xC0000201); // 192.0.2.1

    REQUIRE(out == std::vector<std::uint8_t>{0xC0, 0x00, 0x02, 0x01});
}

TEST_CASE("values written are read back unchanged", "[bytes]") {
    std::vector<std::uint8_t> out;
    ByteWriter writer{out};
    writer.write_u8(0x45);
    writer.write_u16(0x0800);
    writer.write_u32(0xC0000201);
    const std::array<std::uint8_t, 3> tail{0xAA, 0xBB, 0xCC};
    writer.write_bytes(tail);
    REQUIRE(writer.size() == 10);

    ByteReader reader{out};

    const auto u8 = reader.read_u8();
    REQUIRE(u8);
    CHECK(u8.value() == 0x45);

    const auto u16 = reader.read_u16();
    REQUIRE(u16);
    CHECK(u16.value() == 0x0800);

    const auto u32 = reader.read_u32();
    REQUIRE(u32);
    CHECK(u32.value() == 0xC0000201);

    const auto run = reader.read_bytes(3);
    REQUIRE(run);
    REQUIRE(run.value().size() == 3);
    CHECK(run.value()[0] == 0xAA);
    CHECK(run.value()[2] == 0xCC);

    CHECK(reader.remaining() == 0);
    CHECK(reader.offset() == 10);
}

TEST_CASE("write_bytes appends after what the vector already holds", "[bytes]") {
    std::vector<std::uint8_t> out{0x01};
    ByteWriter writer{out};

    writer.write_u16(0x0203);

    REQUIRE(out == std::vector<std::uint8_t>{0x01, 0x02, 0x03});
}

TEST_CASE("a read past the end fails and leaves the offset unchanged", "[bytes]") {
    SECTION("u16 from 1 byte") {
        const std::array<std::uint8_t, 1> one{0x08};
        ByteReader reader{one};

        const auto result = reader.read_u16();

        REQUIRE_FALSE(result);
        CHECK_FALSE(result.error().message.empty());
        CHECK(reader.offset() == 0);
        CHECK(reader.remaining() == 1);
    }

    SECTION("u32 from 3 bytes") {
        const std::array<std::uint8_t, 3> three{0xC0, 0x00, 0x02};
        ByteReader reader{three};

        REQUIRE_FALSE(reader.read_u32());
        CHECK(reader.offset() == 0);
        CHECK(reader.remaining() == 3);
    }

    SECTION("anything from an empty span") {
        ByteReader reader{std::span<const std::uint8_t>{}};

        CHECK_FALSE(reader.read_u8());
        CHECK_FALSE(reader.read_u16());
        CHECK_FALSE(reader.read_u32());
        CHECK_FALSE(reader.read_bytes(1));
        CHECK(reader.offset() == 0);
        CHECK(reader.remaining() == 0);
    }

    SECTION("a failed read after successful ones") {
        const std::array<std::uint8_t, 3> three{0x01, 0x02, 0x03};
        ByteReader reader{three};
        REQUIRE(reader.read_u16());

        REQUIRE_FALSE(reader.read_u16());
        CHECK(reader.offset() == 2);

        // The byte that was too short for a u16 can still be read as a u8.
        const auto last = reader.read_u8();
        REQUIRE(last);
        CHECK(last.value() == 0x03);
    }
}

TEST_CASE("read_bytes(0) succeeds at the end of the buffer", "[bytes]") {
    const std::array<std::uint8_t, 2> two{0x01, 0x02};
    ByteReader reader{two};
    REQUIRE(reader.read_u16());

    const auto run = reader.read_bytes(0);

    REQUIRE(run);
    CHECK(run.value().empty());
    CHECK(reader.offset() == 2);
}

TEST_CASE("store_u16 changes only the two bytes at the offset", "[bytes]") {
    std::array<std::uint8_t, 20> buffer{};
    buffer.fill(0x11);

    netsim::store_u16(buffer, 10, 0xB1E6);

    for (std::size_t i = 0; i < buffer.size(); ++i) {
        INFO("byte " << i);
        if (i == 10) {
            CHECK(buffer[i] == 0xB1);
        } else if (i == 11) {
            CHECK(buffer[i] == 0xE6);
        } else {
            CHECK(buffer[i] == 0x11);
        }
    }
}
