// The same as flac++.steps, by hand: 16 samples to FLAC and back, in memory.
#include <FLAC++/all.h>
#include <algorithm>
#include <cstdio>
#include <cstring>

static void print(long long n) { std::printf("%lld\n", n); }

static FLAC__byte file[20000];
static size_t written, position;

struct Encoder : FLAC::Encoder::Stream {
    FLAC__StreamEncoderWriteStatus write_callback(const FLAC__byte buffer[], size_t bytes, uint32_t samples, uint32_t frame) override {
        std::memcpy(file + written, buffer, bytes);
        written += bytes;
        print(bytes);
        print(samples);
        print(frame);
        return FLAC__STREAM_ENCODER_WRITE_STATUS_OK;
    }
};

struct Decoder : FLAC::Decoder::Stream {
    FLAC__StreamDecoderReadStatus read_callback(FLAC__byte buffer[], size_t* bytes) override {
        const size_t n = std::min(*bytes, written - position);
        std::memcpy(buffer, file + position, n);
        position += n;
        *bytes = n;
        return FLAC__STREAM_DECODER_READ_STATUS_CONTINUE;
    }
    FLAC__StreamDecoderWriteStatus write_callback(const FLAC__Frame* frame, const FLAC__int32* const buffer[]) override {
        print(frame->header.blocksize);
        print(frame->header.sample_rate);
        print(buffer[0][0]);
        print(buffer[0][7]);
        print(buffer[0][15]);
        return FLAC__STREAM_DECODER_WRITE_STATUS_CONTINUE;
    }
    void metadata_callback(const FLAC__StreamMetadata* m) override {
        print(m->type);
        print(m->data.stream_info.total_samples);
        print(m->data.stream_info.bits_per_sample);
    }
    void error_callback(FLAC__StreamDecoderErrorStatus status) override { print(status); }
};

int main() {
    Encoder e;
    print(e.is_valid());
    print(e.set_channels(1));
    print(e.set_bits_per_sample(16));
    print(e.set_sample_rate(44100));
    print(e.set_compression_level(5));
    print(e.init());
    print(e.get_blocksize());
    static FLAC__int32 samples[16];
    samples[0] = 5;
    samples[7] = -1234;
    samples[15] = 32767;
    print(e.process_interleaved(samples, 16));
    print(e.finish());
    std::printf("%s\n", e.get_state().as_cstring());

    Decoder d;
    print(d.init());
    print(d.process_until_end_of_metadata());
    print(d.process_single());
    print(d.get_channels());
    std::printf("%s\n", d.get_state().as_cstring());
    print(d.finish());
}
