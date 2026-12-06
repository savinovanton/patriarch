#include "pat/core/compress.hpp"

#include <zstd.h>

#include <algorithm>
#include <array>
#include <memory>
#include <utility>

namespace pat::core {
namespace {
Error size_mismatch() {
    return {2, "decompressed size differs from the size recorded in the header"};
}
}  // namespace

std::vector<std::uint8_t> compress(std::span<const std::uint8_t> input, int level) {
    std::vector<std::uint8_t> out(ZSTD_compressBound(input.size()));
    const std::size_t written = ZSTD_compress(out.data(), out.size(), input.data(), input.size(), level);
    if (ZSTD_isError(written) != 0) {
        return {};  // cannot happen with a correctly sized output buffer
    }
    out.resize(written);
    return out;
}

Result<std::vector<std::uint8_t>, Error> decompress(std::span<const std::uint8_t> input,
                                                    std::size_t expected_size) {
    using R = Result<std::vector<std::uint8_t>, Error>;
    std::vector<std::uint8_t> out(expected_size);
    const std::size_t produced = ZSTD_decompress(out.data(), out.size(), input.data(), input.size());
    if (ZSTD_isError(produced) != 0) {
        return R::err(Error{1, ZSTD_getErrorName(produced)});
    }
    if (produced != expected_size) {
        return R::err(size_mismatch());
    }
    return R::ok(std::move(out));
}

Result<std::vector<std::uint8_t>, Error> decompress_bounded(std::span<const std::uint8_t> input,
                                                            std::size_t expected_size) {
    using R = Result<std::vector<std::uint8_t>, Error>;
    const std::size_t frame_size = ZSTD_findFrameCompressedSize(input.data(), input.size());
    if (ZSTD_isError(frame_size) != 0) {
        return R::err(Error{1, ZSTD_getErrorName(frame_size)});
    }
    const auto content_size = ZSTD_getFrameContentSize(input.data(), input.size());
    if (frame_size == input.size() && content_size != ZSTD_CONTENTSIZE_UNKNOWN) {
        if (content_size != expected_size) {
            return R::err(size_mismatch());
        }
    }
    // Older/external frames may omit the content size or concatenate frames. Grow only as
    // bytes are decoded, never from their untrusted expected size alone.
    std::unique_ptr<ZSTD_DStream, decltype(&ZSTD_freeDStream)> stream(ZSTD_createDStream(), ZSTD_freeDStream);
    if (!stream) {
        return R::err(Error{1, "cannot create zstd decoder"});
    }
    std::array<std::uint8_t, 64 * 1024> chunk{};
    std::vector<std::uint8_t> out;
    ZSTD_inBuffer source{input.data(), input.size(), 0};
    for (;;) {
        const std::size_t room = expected_size - out.size();
        const std::size_t capacity = room < chunk.size() ? room + 1 : chunk.size();
        ZSTD_outBuffer destination{chunk.data(), capacity, 0};
        const std::size_t before = source.pos;
        const std::size_t remaining = ZSTD_decompressStream(stream.get(), &destination, &source);
        if (ZSTD_isError(remaining) != 0) {
            return R::err(Error{1, ZSTD_getErrorName(remaining)});
        }
        if (destination.pos > room) {
            return R::err(size_mismatch());
        }
        const std::size_t next = out.size() + destination.pos;
        if (next > out.capacity()) {
            const std::size_t growth =
                out.capacity() > expected_size / 2 ? expected_size : out.capacity() * 2;
            out.reserve(std::max(next, growth));
        }
        out.insert(out.end(), chunk.data(), chunk.data() + destination.pos);
        if (remaining == 0 && source.pos == source.size) {
            if (out.size() != expected_size) {
                return R::err(size_mismatch());
            }
            return R::ok(std::move(out));
        }
        if (source.pos == before && destination.pos == 0) {
            return R::err(Error{1, "truncated zstd frame"});
        }
    }
}

}  // namespace pat::core
