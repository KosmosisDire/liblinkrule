// The same as sfml.steps, by hand.
#include <SFML/Graphics.hpp>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <locale>

static void print(long long n) { std::printf("%lld\n", n); }
static void bits(float f) {
    std::uint32_t n;
    std::memcpy(&n, &f, sizeof n);
    std::printf("%016llx\n", static_cast<unsigned long long>(n));
}

static const char picture[] = "P6 2 2 255\nabcdefghijkl";
static long long position = 3, reads; // so that not being asked to seek shows

struct Stream : sf::InputStream {
    std::optional<std::size_t> read(void* data, std::size_t size) override {
        const std::size_t n = std::min<std::size_t>(size, 23 - position);
        std::memcpy(data, picture + position, n);
        position += n;
        ++reads;
        return n;
    }
    std::optional<std::size_t> seek(std::size_t to) override { return position = to; }
    std::optional<std::size_t> tell() override { return position; }
    std::optional<std::size_t> getSize() override { return 23; }
};

int main() {
    const sf::Color color(200, 100, 50, 255);
    print(color.toInteger());
    sf::Image image(sf::Vector2u(3, 2), color);
    print(image.getSize().x);
    print(image.getSize().y);
    image.setPixel({1, 0}, sf::Color(1, 2, 3, 4));
    image.flipHorizontally();
    image.flipVertically();
    print(image.getPixel({1, 1}).a);
    print(image.getPixel({0, 0}).r);
    print(image.getPixelsPtr()[17]);

    sf::Transform t;
    t.translate({10.5f, -4});
    t.rotate(sf::degrees(30));
    t.scale({2, 3});
    const sf::Vector2f p = t.transformPoint({1.25f, 7});
    bits(p.x);
    bits(p.y);
    bits(t.getInverse().getMatrix()[0]);

    sf::String s("a picture");
    s.insert(2, sf::String("small "));
    print(static_cast<long long>(s.getSize()));
    print(static_cast<long long>(s.find(sf::String("pic"), 0)));
    const std::string narrow = s.toAnsiString();
    print(static_cast<long long>(narrow.size()));
    std::printf("%s\n", narrow.c_str());

    try {
        sf::Image broken("no picture", 10);
    } catch (const std::exception& e) {
        std::printf("%s\n", e.what());
    }

    Stream stream;
    sf::Image loaded;
    print(loaded.loadFromStream(stream));
    print(loaded.getSize().x);
    print(loaded.getPixel({1, 1}).b);
    print(loaded.getPixel({0, 0}).r);
    print(reads);
}
