// The same as zlib.steps, by hand.
#include <cstdio>
#include <cstring>
#include <zlib.h>

static void print(long long n) { std::printf("%lld\n", n); }

int main() {
    const char text[] = "what is said twice is said twice, and what is said twice is short";
    const Bytef* const in = reinterpret_cast<const Bytef*>(text);
    std::printf("%s\n", zlibVersion());
    print(crc32(0, in, 65));
    print(adler32(1, in, 65));
    print(compressBound(65));

    static Bytef small[200], back[200];
    uLongf small_size = 200, back_size = 200;
    print(compress2(small, &small_size, in, 65, Z_BEST_COMPRESSION));
    print(small_size);
    print(uncompress(back, &back_size, small, small_size));
    print(back_size);
    std::printf("%.*s\n", 65, reinterpret_cast<char*>(back));
    small[5] = 7;
    back_size = 200;
    print(uncompress(back, &back_size, small, small_size));

    static z_stream s;
    print(deflateInit_(&s, 6, ZLIB_VERSION, sizeof(z_stream)));
    s.next_in = const_cast<Bytef*>(in);
    s.avail_in = 65;
    s.next_out = small;
    for (int i = 0; i < 3; ++i) {
        s.avail_out = 20;
        print(deflate(&s, Z_FINISH));
        print(s.total_out);
    }
    print(s.avail_out);
    print(s.adler);
    print(deflateEnd(&s));
    print(inflateInit_(&s, "0.9", sizeof(z_stream)));
    print(inflateInit_(&s, ZLIB_VERSION, sizeof(z_stream)));
    s.next_in = small;
    s.avail_in = 3;
    s.next_out = back;
    s.avail_out = 200;
    print(inflate(&s, Z_NO_FLUSH));
    s.next_in = back;
    s.avail_in = 50;
    print(inflate(&s, Z_NO_FLUSH));
    std::printf("%s\n", s.msg);
    print(inflateEnd(&s));
}
