// The same as opencv.steps, by hand: a picture made, drawn on, converted, blurred and read, and errors.
#include <cstdio>
#include <cstring>
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

static void print(long long n) { std::printf("%lld\n", n); }
template <class T, class Bits> static void bits(T x) {
    Bits n;
    std::memcpy(&n, &x, sizeof n);
    std::printf("%016llx\n", static_cast<unsigned long long>(n));
}
static int CV_CDECL quiet(int status, const char*, const char* what, const char*, int, void* data) {
    print(status);
    std::printf("%s\n", what);
    print(*static_cast<int*>(data));
    return 0;
}

int main() {
    cv::Mat image(48, 64, CV_8UC3, cv::Scalar(10, 20, 30));
    print(image.rows);
    print(image.cols);
    print(image.channels());
    print(image.type());
    print(static_cast<long long>(image.total()));
    const cv::Point from(8, 8), to = from + cv::Point(32, 22);
    print(to == cv::Point(40, 30));
    print(to == from);
    cv::rectangle(image, from, to, cv::Scalar(200, 100, 50), cv::FILLED);
    for (int i = 0; i < 3; ++i) print(image.at<cv::Vec3b>(10, 10)[i]);
    print(image.at<cv::Vec3b>(7, 10)[2]);

    cv::Mat gray, soft, real;
    cv::cvtColor(image, gray, cv::COLOR_BGR2GRAY);
    print(gray.channels());
    print(gray.at<unsigned char>(10, 10));
    const cv::Size size = cv::Size(2, 1) + cv::Size(3, 4);
    print(size == cv::Size(5, 5));
    print(size == cv::Size(5, 4));
    cv::GaussianBlur(gray, soft, size, 1.25);
    for (int x = 5; x < 12; ++x) print(soft.at<unsigned char>(8, x));
    soft.convertTo(real, CV_32F, 0.25, 1);
    bits<float, unsigned>(real.at<float>(8, 8));
    const cv::Scalar middle = cv::mean(real);
    bits<double, unsigned long long>(middle.val[0]);

    cv::Mat same(gray);
    print(same.data == gray.data);
    same.at<unsigned char>(0, 0) = 77;
    print(gray.at<unsigned char>(0, 0));
    cv::Mat more = gray + soft;
    print(more.at<unsigned char>(10, 10));
    more = cv::Mat::zeros(3, 4, CV_8UC1);
    print(more.rows);
    print(cv::countNonZero(more));

    int given = 7;
    cv::redirectError(quiet, &given);
    try {
        cv::cvtColor(gray, soft, cv::COLOR_BGR2GRAY);
    } catch (const std::exception& e) {
        std::printf("%s\n", e.what());
    }
    try {
        cv::blur(gray, soft, cv::Size(0, 3));
    } catch (const std::exception& e) {
        std::printf("%s\n", e.what());
    }
    print(soft.rows);
    std::fflush(stdout); // with cl, one exit in forty lost everything: OpenCV has threads then
}
