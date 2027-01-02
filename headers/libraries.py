"""The one list of libraries, for headers/check.py (are the headers understood?) and headers/real.py (does it link and run?)."""
import collections

# place: whose build of it: "gnu" what Ubuntu installs, "microsoft" what vcpkg has built with cl, "ours" the LLVM
# that linkrule itself is built with, "source" what headers/build.py builds with the compiler of the row, "prebuilt" an archive of PREBUILT
# that its makers built, or what the Linux distribution installs. std: the C++ standard, or "c".
# folder: what has to be searched for its headers, below the place's own. headers: a name with * stands for all such files, without those
# in `without`. code: what templates are to be made. own: parts of the paths of its files. libs: what it was built to, below the
# place's folder for that; none: it is only read, or, if headers/build.py installs it, there is nothing but headers. needs: other libraries that it was built with.
# words: more for GCC and Clang, as -fno-rtti for a library without type info: what derives from its classes would ask for theirs.
# debug: what its debug build defines besides, and its users have to. refused: {a part of a compiler's name: why the library cannot be built with it}.
# archive: the name in PREBUILT, if it is not the library's own: one archive can have several libraries, or one for C and for C++.
# strict: cl gets /Zc:__cplusplus and /permissive-, and the reader the same __cplusplus: its __clang__ stays, so it sees the library ask for the standard there.
Library = collections.namedtuple("Library", "name place std headers folder code more own libs without defines needs debug refused strict words archive", defaults=("", "", (), (), (), (), (), (), (), {}, False, (), ""))

# The components of LLVM that core, support and scalaropts need, by `llvm-config --link-static --libnames core scalaropts`.
LLVM = [f"LLVM{c}" for c in ("Core Support ScalarOpts InstCombine AggressiveInstCombine TransformUtils Analysis ProfileData Symbolize DebugInfoBTF DebugInfoPDB DebugInfoMSF DebugInfoCodeView "
                             "DebugInfoDWARF Object TextAPI MCParser IRReader AsmParser MC BitReader Remarks BitstreamReader BinaryFormat TargetParser Demangle").split()]


def llvm(place, libs, needs):
    return Library("llvm", place, 17, ["llvm/IR/IRBuilder.h", "llvm/IR/LLVMContext.h", "llvm/IR/LegacyPassManager.h", "llvm/IR/Module.h", "llvm/IR/Verifier.h", "llvm/Pass.h", "llvm/Support/raw_ostream.h", "llvm/Transforms/Scalar.h"],
                   code="template class llvm::ArrayRef<llvm::Type*>; template class llvm::IRBuilder<>; typedef llvm::ArrayRef<llvm::Type*> Types;"
                        "typedef llvm::ArrayRef<llvm::OperandBundleDef> Bundles; typedef llvm::IRBuilder<> Builder;",
                   own=["/include/llvm/"], libs=libs, needs=needs, defines=["NDEBUG"])  # as it was built: without it inline functions call what only a build with assertions has


LIBRARIES = [
    Library("fmt", "gnu", 17, ["fmt/format.h", "fmt/chrono.h", "fmt/ostream.h", "fmt/ranges.h"], code="template class fmt::basic_memory_buffer<char, 100>;"),
    Library("sdl", "gnu", 17, ["SDL.h"], "SDL2", more=["x86_64-linux-gnu"]),
    Library("sdl", "gnu", "c", ["SDL.h"], "SDL2", more=["x86_64-linux-gnu"]),
    Library("spdlog", "gnu", 17, ["spdlog/spdlog.h", "spdlog/sinks/basic_file_sink.h"]),
    Library("bullet", "gnu", 14, ["btBulletDynamicsCommon.h"], "bullet"),
    Library("eigen", "gnu", 14, ["Eigen/Dense"], "eigen3", "typedef Eigen::Matrix4f M0; typedef Eigen::MatrixXd M1; typedef Eigen::Quaternionf M2;"),
    Library("opencv", "gnu", 14, ["opencv2/core.hpp", "opencv2/imgproc.hpp"], "opencv4"),
    Library("gtest", "gnu", 14, ["gtest/gtest.h"]),
    Library("sfml", "microsoft", 17, ["SFML/Audio.hpp", "SFML/Graphics.hpp", "SFML/Network.hpp", "SFML/System.hpp", "SFML/Window.hpp"], own=["/SFML/"], libs=["sfml-*.lib"]),
    Library("clang", "microsoft", 17, ["clang/AST/ASTContext.h", "clang/AST/DeclCXX.h", "clang/AST/ExprCXX.h", "clang/Sema/Sema.h", "clang/Frontend/CompilerInstance.h"],
            own=["/include/clang/", "/include/llvm/"], libs=["clang*.lib", "LLVM*.lib"], needs=["zlib.lib", "zstd.lib"]),
    llvm("microsoft", [f"{n}.lib" for n in LLVM], ["zlib.lib", "zstd.lib"]),
    llvm("ours", LLVM, ["-lz", "-lzstd", "-ltinfo"]),
    Library("flac++", "microsoft", 17, ["FLAC++/all.h"], own=["/FLAC++/"], libs=["FLAC++.lib"]),
    Library("flac", "microsoft", "c", ["FLAC/all.h"], own=["/FLAC/"], libs=["FLAC.lib"]),
    Library("freetype", "microsoft", "c", ["ft2build.h", "freetype/freetype.h", "freetype/ft*.h"], own=["/freetype/"], libs=["freetype.lib"],
            without=["freetype/ftchapters.h", "freetype/ftmac.h", "freetype/fterrdef.h"]),
    Library("zlib", "microsoft", "c", ["zlib.h"], own=["/zlib.h"], libs=["zlib.lib"]),
    Library("zstd", "microsoft", "c", ["zstd.h", "zdict.h", "zstd_errors.h"], own=["/zstd.h", "/zdict.h", "/zstd_errors.h"], libs=["zstd.lib"]),
    Library("brotli", "microsoft", "c", ["brotli/encode.h", "brotli/decode.h"], own=["/brotli/"], libs=["brotli*.lib"]),
    Library("libpng", "microsoft", "c", ["png.h"], own=["/png.h"], libs=["libpng16.lib"]),
    Library("bzip2", "microsoft", "c", ["bzlib.h"], own=["/bzlib.h"], libs=["bz2.lib"]),
    Library("vorbis", "microsoft", "c", ["vorbis/codec.h", "vorbis/vorbisenc.h", "vorbis/vorbisfile.h", "ogg/ogg.h"], own=["/vorbis/", "/ogg/"], libs=["vorbis*.lib", "ogg.lib"]),
    Library("spdlog", "source", 17, ["spdlog/spdlog.h", "spdlog/sinks/basic_file_sink.h", "spdlog/sinks/ostream_sink.h", "spdlog/sinks/base_sink.h"],
            code="template std::shared_ptr<spdlog::sinks::sink>::shared_ptr(spdlog::sinks::sink*);", own=["/include/spdlog/"],
            libs=["spdlog*"], defines=["SPDLOG_COMPILED_LIB"]),
    Library("bullet", "source", 17, ["btBulletDynamicsCommon.h"], "bullet", own=["/include/bullet/"], libs=["BulletDynamics*", "BulletCollision*", "LinearMath*"]),
    Library("yaml-cpp", "source", 17, ["yaml-cpp/yaml.h", "yaml-cpp/eventhandler.h"],
            code="template YAML::Node YAML::Node::operator[](const std::string&); template YAML::Node YAML::Node::operator[](const int&);"
                 "template YAML::Node& YAML::Node::operator=(const int&); template YAML::Node::Node(const std::string&);"
                 "template int YAML::Node::as<int>() const; template double YAML::Node::as<double>() const;"
                 "template std::string YAML::Node::as<std::string>() const; template class std::basic_istringstream<char>;",
            own=["/yaml-cpp/"], libs=["yaml-cpp*"], defines=["YAML_CPP_STATIC_DEFINE"]),
    Library("re2", "source", 17, ["re2/re2.h", "re2/set.h"], code="template re2::RE2::Arg::Arg(int*);", own=["/re2/"], libs=["re2*"], needs=["absl_*"]),
    Library("jolt", "source", 17, ["Jolt/Jolt.h", "Jolt/Core/Reference.h", "Jolt/Physics/Body/BodyID.h", "Jolt/Physics/Collision/Shape/ScaleHelpers.h", "Jolt/RegisterTypes.h", "Jolt/Core/*.h", "Jolt/Math/*.h", "Jolt/Geometry/*.h", "Jolt/Skeleton/*.h", "Jolt/Physics/**/*.h"],
            own=["/Jolt/"], libs=["Jolt*"], defines=["JPH_OBJECT_LAYER_BITS=16", "JPH_DEBUG_RENDERER", "JPH_PROFILE_ENABLED", "JPH_OBJECT_STREAM"], debug=["JPH_DEBUG"],
            without=["Jolt/Physics/Hair/Hair.h", "Jolt/Physics/Hair/HairSettings.h"]),  # they need a shader that is not installed
    Library("json", "source", 17, ["nlohmann/json.hpp"],
            code="template nlohmann::json nlohmann::json::parse(const std::string&, nlohmann::json::parser_callback_t, bool, bool);"
                 "template nlohmann::json& nlohmann::json::operator[](const char*);"
                 "template int nlohmann::json::get<int>() const;"
                 "template double nlohmann::json::get<double>() const;"
                 "template std::string nlohmann::json::get<std::string>() const;",
            own=["/nlohmann/"]),
    Library("abseil", "source", 17, ["absl/*/*.h"],
            code="typedef absl::strings_internal::Splitter<absl::ByChar, absl::AllowEmpty, std::string_view> Pieces; typedef absl::strings_internal::SplitIterator<Pieces> Piece;"
                 "template Pieces absl::StrSplit<char>(absl::strings_internal::ConvertibleToStringView, char); template class absl::strings_internal::SplitIterator<Pieces>;"
                 "typedef absl::flat_hash_map<std::string, int> Stock; typedef Stock::raw_hash_map StockMap; typedef Stock::raw_hash_set StockSet; typedef Stock::iterator StockIterator;"
                 "template class absl::flat_hash_map<std::string, int>;"
                 "template int& Stock::raw_hash_map::operator[]<std::string>(const std::string&);"
                 "template StockIterator Stock::raw_hash_set::find<std::string>(const std::string&);"
                 "template size_t Stock::raw_hash_set::erase<std::string>(const std::string&);"
                 "template class absl::StatusOr<int>; template absl::StatusOr<int>::StatusOr(const absl::Status&); template absl::StatusOr<int>::StatusOr(int&&);",
            own=["/absl/"], libs=["absl_*"],
            without=[f"absl/{h}.h" for h in ("container/btree_test", "hash/hash_testing", "log/scoped_mock_log", "random/mock_distributions", "random/mocking_bit_gen", "status/status_matchers",
                                             "strings/cord_test_helpers", "strings/cordz_test_helpers")]),  # for tests, most with GoogleMock
    Library("imgui", "source", 17, ["imgui.h", "imgui_internal.h"],
            code="typedef int* Int; typedef float* Float; typedef bool* Bool; typedef float (*Height)(void*, int); typedef ImDrawVert* Corner; typedef ImVector<int> Numbers;"
                 "template Numbers::ImVector(); template Numbers::~ImVector(); template void Numbers::push_back(const int&); template int* Numbers::insert(const int*, const int&);"
                 "template int Numbers::find_index(const int&) const; template int& Numbers::back();",  # not all of them: clear_delete() is for pointers only
            own=["/include/imgui", "/include/imconfig", "/include/imstb"], libs=["imgui*"]),
    Library("opencv", "source", 17, ["opencv2/core.hpp", "opencv2/imgproc.hpp"],
            code="typedef int* Int; typedef cv::_InputArray In; typedef cv::_OutputArray Out; typedef cv::_InputOutputArray InOut;"  # in another namespace with /MDd
                 "template unsigned char& cv::Mat::at<unsigned char>(int, int); template float& cv::Mat::at<float>(int, int); template cv::Vec3b& cv::Mat::at<cv::Vec3b>(int, int);"
                 "template cv::Point cv::operator+ <int>(const cv::Point&, const cv::Point&); template bool cv::operator== <int>(const cv::Point&, const cv::Point&);"
                 "template cv::Size cv::operator+ <int>(const cv::Size&, const cv::Size&); template bool cv::operator== <int>(const cv::Size&, const cv::Size&);",
            own=["/opencv2/"], libs=["opencv_*", "zlib*"]),
    Library("qt", "prebuilt", 17, ["QtCore/QtCore", "QtGui/QtGui", "QtWidgets/QtWidgets"],
            # connect() takes the function by value in Qt 6.4 and by reference in 6.8.
            code="typedef void (*Gone)(QObject*); typedef void (*Clicked)(bool); template <class F> using Given = std::conditional_t<(QT_VERSION < 0x060500), F, F&&>;"
                 "template QMetaObject::Connection QObject::connect<void (QObject::*)(QObject*), Gone>(const QObject*, void (QObject::*)(QObject*), const QObject*, Given<Gone>, Qt::ConnectionType);"
                 "template QMetaObject::Connection QObject::connect<void (QAbstractButton::*)(bool), Clicked>(const QAbstractButton*, void (QAbstractButton::*)(bool), const QObject*, Given<Clicked>, Qt::ConnectionType);",
            own=["/QtCore/", "/QtGui/", "/QtWidgets/"], libs=["Qt6Core", "Qt6Gui", "Qt6Widgets"], strict=True),
    Library("juce", "source", 17, [f"juce_{m}/juce_{m}.h" for m in ("core", "events", "data_structures", "graphics", "gui_basics", "audio_basics", "audio_processors_headless")],
            code="typedef float* Float; typedef unsigned int* Pixels; typedef std::unique_ptr<juce::AudioProcessor> Owner; typedef std::optional<juce::AudioProcessorGraph::NodeID> Number; "
                 "template juce::ParameterID::ParameterID(juce::String&, int);",
            own=["/include/juce_"], libs=["juce*"], defines=["NDEBUG", "JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1", "JUCE_USE_CURL=0", "JUCE_USE_WEBP=0"],  # the last three are those of LISTS
            needs=["-lfreetype", "-lfontconfig"], refused={"MinGW": "juce_TargetPlatform.h has an #error for it"}, strict=True),
    # What its include/config and the makers' GN files define (see docs/verification.md); without NDEBUG classes have more in them.
    Library("skia", "prebuilt", 20, ["include/core/*.h", "include/effects/*.h", "include/pathops/*.h", "include/utils/*.h", "include/encode/SkPngEncoder.h"],
            code="template class sk_sp<SkSurface>; template class sk_sp<SkImage>; template class sk_sp<SkShader>; template class sk_sp<SkData>; template class sk_sp<SkPicture>;"
                 "typedef std::optional<SkPath> MaybePath; template class std::optional<SkPath>; typedef SkSpan<const SkColor4f> Colors4f; template class sk_sp<SkColorSpace>;",
            own=["/include/core/", "/include/effects/", "/include/pathops/", "/include/utils/", "/include/encode/"], libs=["skia", "sksg"],  # on Linux and the Mac the path operations are only in the second
            defines=["NDEBUG", "SK_CODEC_DECODES_BMP", "SK_CODEC_DECODES_WBMP", "SK_ENABLE_PRECOMPILE", "SK_GANESH", "SK_DISABLE_TRACING"]),
    # WebGPU by Google, its C++ interface and the C one. `Got...` are the pointers that a program without lambdas passes.
    Library("dawn", "prebuilt", 20, ["webgpu/webgpu_cpp.h", "webgpu/webgpu_cpp_print.h", "dawn/dawn_proc_table.h", "dawn/native/*.h"],
            code="typedef void (*GotAdapter)(wgpu::RequestAdapterStatus, wgpu::Adapter, wgpu::StringView, wgpu::Adapter*); typedef void (*GotDevice)(wgpu::RequestDeviceStatus, wgpu::Device, wgpu::StringView, wgpu::Device*);"
                 "typedef void (*Mapped)(wgpu::MapAsyncStatus, wgpu::StringView, int*); typedef void (*Wrong)(const wgpu::Device&, wgpu::ErrorType, wgpu::StringView, int*);"
                 "typedef void (*Lost)(const wgpu::Device&, wgpu::DeviceLostReason, wgpu::StringView, int*); typedef const char* const Word; typedef std::vector<dawn::native::Adapter> Adapters;"
                 "template wgpu::Future wgpu::Instance::RequestAdapter<GotAdapter, wgpu::Adapter*>(const wgpu::RequestAdapterOptions*, wgpu::CallbackMode, GotAdapter, wgpu::Adapter*) const;"
                 "template wgpu::Future wgpu::Adapter::RequestDevice<GotDevice, wgpu::Device*>(const wgpu::DeviceDescriptor*, wgpu::CallbackMode, GotDevice, wgpu::Device*) const;"
                 "template wgpu::Future wgpu::Buffer::MapAsync<Mapped, int*>(wgpu::MapMode, size_t, size_t, wgpu::CallbackMode, Mapped, int*) const;"
                 "template void wgpu::DeviceDescriptor::SetUncapturedErrorCallback<Wrong, int*>(Wrong, int*); template void wgpu::DeviceDescriptor::SetDeviceLostCallback<Lost, int*>(wgpu::CallbackMode, Lost, int*);"
                 "template class std::vector<dawn::native::Adapter>; typedef std::integral_constant<wgpu::BackendType, LR_BACKEND> Backend; template struct std::integral_constant<wgpu::BackendType, LR_BACKEND>;",
            own=["/include/webgpu/", "/include/dawn/"], libs=["webgpu_dawn"], without=["dawn/native/VulkanBackend.h", "dawn/native/MetalBackend.h"]),  # they need Vulkan's headers and Objective-C
    Library("webgpu", "prebuilt", "c", ["webgpu/webgpu.h"], own=["/include/webgpu/", "/include/dawn/"], libs=["webgpu_dawn"], archive="dawn"),
]


# What is built here from the library's own archive (place "source"): headers/build.py. sha256: of the archive. options: for cmake. after:
# other sources that it needs, built before and found by it. folder: where its CMakeLists.txt is.
Source = collections.namedtuple("Source", "version url sha256 options after folder", defaults=((), (), ""))

SOURCES = {
    "spdlog": Source("1.15.3", "https://github.com/gabime/spdlog/archive/refs/tags/v1.15.3.tar.gz", "15a04e69c222eb6c01094b5c7ff8a249b36bb22788d72519646fb85feb267e67",
                     ["-DSPDLOG_BUILD_EXAMPLE=OFF"]),
    "bullet": Source("3.25", "https://github.com/bulletphysics/bullet3-legacy/archive/refs/tags/3.25.tar.gz", "5d96d106d1188997c6ef3975ca9e475053df80b5db64fe45f3945efb0d17d7b3",
                     ["-DBUILD_BULLET2_DEMOS=OFF", "-DBUILD_CPU_DEMOS=OFF", "-DBUILD_OPENGL3_DEMOS=OFF", "-DBUILD_EXTRAS=OFF", "-DBUILD_UNIT_TESTS=OFF", "-DBUILD_BULLET3=OFF",
                      "-DBUILD_PYBULLET=OFF", "-DUSE_GRAPHICAL_BENCHMARK=OFF", "-DUSE_MSVC_RUNTIME_LIBRARY_DLL=ON", "-DINSTALL_LIBS=ON"]),
    "yaml-cpp": Source("0.8.0", "https://github.com/jbeder/yaml-cpp/archive/refs/tags/0.8.0.tar.gz", "fbe74bbdcee21d656715688706da3c8becfd946d92cd44705cc6098bb23b3a16",
                       ["-DYAML_CPP_BUILD_TESTS=OFF", "-DYAML_CPP_BUILD_TOOLS=OFF", "-DYAML_CPP_BUILD_CONTRIB=OFF"]),
    "abseil": Source("20250512.1", "https://github.com/abseil/abseil-cpp/archive/refs/tags/20250512.1.tar.gz", "9b7a064305e9fd94d124ffa6cc358592eb42b5da588fb4e07d09254aa40086db",
                     ["-DABSL_PROPAGATE_CXX_STD=ON", "-DBUILD_TESTING=OFF"]),
    "re2": Source("2025-08-12", "https://github.com/google/re2/archive/0f6c07eae69151e606acb3d9232750c3442dff23.tar.gz",
                  "c3b1684ccfa80d21eec461ed8d610e7f371c07d3089959da2766110a4e5caf69", ["-DRE2_BUILD_TESTING=OFF"], ["abseil"]),
    # For any x86-64 processor and with type info, so that every compiler gets the same defines: those of the row above are the ones that its CMake exports.
    "jolt": Source("5.7.0", "https://github.com/jrouwe/JoltPhysics/archive/refs/tags/v5.7.0.tar.gz", "9a0a405f2375dc4bd9f72486c56e1cbc7794c6a62e42fc48fadea45dfc93dacc",
                   [f"-D{o}=OFF" for o in ("TARGET_UNIT_TESTS TARGET_HELLO_WORLD TARGET_PERFORMANCE_TEST TARGET_SAMPLES TARGET_VIEWER INTERPROCEDURAL_OPTIMIZATION GENERATE_DEBUG_SYMBOLS "
                                           "ENABLE_ALL_WARNINGS FLOATING_POINT_EXCEPTIONS_ENABLED USE_STATIC_MSVC_RUNTIME_LIBRARY JPH_USE_DX12 JPH_USE_VK JPH_USE_MTL JPH_USE_CPU_COMPUTE "
                                           "USE_SSE4_1 USE_SSE4_2 USE_AVX USE_AVX2 USE_LZCNT USE_TZCNT USE_F16C USE_FMADD").split()] + ["-DCPP_RTTI_ENABLED=ON"], folder="Build"),
    "json": Source("3.12.0", "https://github.com/nlohmann/json/archive/refs/tags/v3.12.0.tar.gz", "4b92eb0c06d10683f7447ce9406cb97cd4b453be18d7279320f7b2f025c10187", ["-DJSON_BuildTests=OFF"]),
    "imgui": Source("1.92.5", "https://github.com/ocornut/imgui/archive/refs/tags/v1.92.5.tar.gz", "0eb50fe9aeba1a51f96b5843c7f630a32ed2e9362d693c61b87e4fa870cf826d", []),
    # Two modules and the zlib that it brings; nothing that it would load from elsewhere, and only what every x86-64 or arm64 processor can do.
    "opencv": Source("4.12.0", "https://github.com/opencv/opencv/archive/refs/tags/4.12.0.tar.gz", "44c106d5bb47efec04e531fd93008b3fcd1d27138985c5baf4eafac0e1ec9e9d",
                      [f"-D{o}=OFF" for o in ("WITH_ADE WITH_AVIF WITH_CAROTENE WITH_CLP WITH_CUDA WITH_DIRECTX WITH_DIRECTML WITH_DSHOW WITH_EIGEN WITH_FASTCV WITH_FFMPEG WITH_FLATBUFFERS "
                                              "WITH_GDAL WITH_GSTREAMER WITH_GTK WITH_HALIDE WITH_IPP WITH_ITT WITH_JASPER WITH_JPEG WITH_KLEIDICV WITH_LAPACK WITH_MSMF WITH_NDSRVP WITH_OBSENSOR "
                                              "WITH_OPENCL WITH_OPENEXR WITH_OPENGL WITH_OPENJPEG WITH_OPENVX WITH_PNG WITH_PROTOBUF WITH_QUIRC WITH_TBB WITH_TIFF WITH_V4L WITH_VA WITH_VULKAN "
                                              "WITH_WAYLAND WITH_WEBP WITH_WIN32UI BUILD_opencv_apps BUILD_opencv_js BUILD_opencv_python3 BUILD_JAVA BUILD_PACKAGE BUILD_PERF_TESTS BUILD_TESTS "
                                              "BUILD_EXAMPLES BUILD_DOCS BUILD_WITH_STATIC_CRT PARALLEL_ENABLE_PLUGINS OPENCV_GENERATE_PKGCONFIG OPENCV_GENERATE_SETUPVARS").split()] +
                     ["-DBUILD_LIST=core,imgproc", "-DBUILD_ZLIB=ON", "-DCPU_BASELINE=", "-DCPU_DISPATCH=", "-DOPENCV_INCLUDE_INSTALL_PATH=include",
                      "-DOPENCV_LIB_INSTALL_PATH=lib", "-DOPENCV_3P_LIB_INSTALL_PATH=lib"]),
    "juce": Source("9.0.7", "https://github.com/juce-framework/JUCE/archive/refs/tags/9.0.7.tar.gz", "3c05d36036cd218d4102183e202175a73560b97b083ae3b31a39e02ea012d4d9", []),
}

# The CMakeLists.txt of those that have none, or, as JUCE, one that first builds a program of its own and installs no library.
LISTS = {
    "imgui": """cmake_minimum_required(VERSION 3.15)
project(imgui CXX)
add_library(imgui STATIC imgui.cpp imgui_demo.cpp imgui_draw.cpp imgui_tables.cpp imgui_widgets.cpp)
target_compile_definitions(imgui PRIVATE IMGUI_DISABLE_WIN32_DEFAULT_IME_FUNCTIONS) # no imm32.lib; the headers do not ask for it
install(TARGETS imgui ARCHIVE DESTINATION lib)
install(FILES imgui.h imconfig.h imgui_internal.h imstb_rectpack.h imstb_textedit.h imstb_truetype.h DESTINATION include)
""",
    "juce": """cmake_minimum_required(VERSION 3.15)
project(juce C CXX)
set(kind cpp)
if(APPLE)
  enable_language(OBJCXX)
  set(CMAKE_OBJCXX_STANDARD 17)
  set(kind mm)
endif()
set(names core events data_structures graphics gui_basics audio_basics audio_processors_headless)
add_library(juce STATIC)
foreach(name ${names})
  file(GLOB parts modules/juce_${name}/juce_${name}_*.cpp modules/juce_${name}/juce_${name}_*.c)
  target_sources(juce PRIVATE modules/juce_${name}/juce_${name}.${kind} ${parts})
  install(DIRECTORY modules/juce_${name} DESTINATION include FILES_MATCHING PATTERN "*.h")
endforeach()
target_include_directories(juce PRIVATE modules)
target_compile_definitions(juce PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 JUCE_USE_CURL=0 JUCE_USE_WEBP=0)
if(MSVC)
  target_compile_options(juce PRIVATE /bigobj)
elseif(NOT APPLE)
  find_package(Freetype REQUIRED)
  target_include_directories(juce PRIVATE ${FREETYPE_INCLUDE_DIRS})
endif()
install(TARGETS juce ARCHIVE DESTINATION lib)
""",
}


# What its makers built, for place "prebuilt". archives: an Archive for each triple of a compiler; zip, 7z or tar. include, lib: the folders in it, * stands for any name.
# static: static libraries, and not DLLs beside import libraries. linux: where a distribution's package has the headers, below
# /usr/include; * is the processor's folder. Without it Linux has an archive, too, or nothing.
Prebuilt = collections.namedtuple("Prebuilt", "version archives linux include lib static", defaults=("", "include", "lib", False))
# defines, words: of this build alone, besides those of the library. system: what it needs of the system, as words for the linker. static_runtime: with cl it was
# built for the static one. least: the first version of cl, or of GCC on Linux, whose C++ library has all that a static library calls: that of an older one does not link. beside: DLLs of the system that it looks for only in the program's folder.
Archive = collections.namedtuple("Archive", "url sha256 defines system words static_runtime least beside", defaults=((), (), (), False, "", ()))


def prebuilt(library):
    return PREBUILT[library.archive or library.name]


QT = "https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_683/qt6_683/qt.qt6.683.win64_"
SKIA = "https://github.com/aseprite/skia/releases/download/m151-a90155cff0/Skia-"
# Newer releases need the C++ library of cl 19.51 on Windows.
DAWN = "https://github.com/google/dawn/releases/download/v20260423.175430/Dawn-31e25af254ab572c77054edec4946d2244e184dd-"
DAWN_ON_MAC = ["LR_BACKEND=wgpu::BackendType::Metal"], [f"-Wl,-framework,{f}" for f in ("Foundation", "IOSurface")]
SKIA_ON_MAC = ["SK_ASSUME_GL=1", "SK_USE_PERFETTO", "SK_ENABLE_API_AVAILABLE"], [f"-Wl,-framework,{f}" for f in ("AppKit", "ApplicationServices", "OpenGL")]
PREBUILT = {
    "qt": Prebuilt("6.8.3", {
        "x86_64-pc-windows-msvc": Archive(QT + "msvc2022_64/6.8.3-0-202503201308qtbase-Windows-Windows_11_23H2-MSVC2022-Windows-Windows_11_23H2-X86_64.7z",
                                          "41688269fac0565db956c66d9eecae777d16197e0c02cd81b88640c1f5d73d3f"),
        "x86_64-w64-windows-gnu": Archive(QT + "mingw/6.8.3-0-202503201308qtbase-Windows-Windows_10_22H2-Mingw-Windows-Windows_10_22H2-X86_64.7z",
                                          "a2cd09053e907b161d84696ec5f1c316cfc089482c5b04de9141b949fa19acd1"),
    }, "*/qt6"),
    # By the makers of Aseprite, who link it themselves: built with Clang, on Windows for cl's library and linker, on Linux with GNU's library.
    "skia": Prebuilt("m151-a90155cff0", {
        "x86_64-pc-windows-msvc": Archive(SKIA + "Windows-Release-x64.zip", "2e8514fb498f5528a2e9396eb8f16892c1b81cce504a7e7b1d38dcb2e1f12881", system=["gdi32.lib", "opengl32.lib"], static_runtime=True),
        "x86_64-unknown-linux-gnu": Archive(SKIA + "Linux-Release-x64.zip", "456ba97a057338a8d58631a962f8012dc7ecba580713034bb351d223fed5f9e2",
                                            ["SK_R32_SHIFT=16", "SK_USE_PERFETTO"], ["-lfontconfig", "-lGL"], ["-fno-rtti"]),
        "arm64-apple-macos12": Archive(SKIA + "macOS-Release-arm64.zip", "c930944180c14cc7b5de4e3d1fe63efad8b9e1e1edcd7709abafa696e44b4d42", *SKIA_ON_MAC),
        "x86_64-apple-macos12": Archive(SKIA + "macOS-Release-x64.zip", "c82392a634a86ec9307cb445f00472a482621a94753ad9271251e6cc594ccccf", *SKIA_ON_MAC),
    }, include="", lib="out/*", static=True),
    # Of its own GitHub Actions: cl 19.44, GCC 14 on an old Linux, Apple's Clang. LR_BACKEND is ours: the one that the scenario uses there.
    "dawn": Prebuilt("20260423.175430", {
        "x86_64-pc-windows-msvc": Archive(DAWN + "windows-latest-Release.tar.gz", "fbfd98f7b2faf47987c80dcc4178cb042af09752b1f6f1541600fca8902258ef", ["LR_BACKEND=wgpu::BackendType::D3D12"],
                                          ["onecore_apiset.lib", "dxguid.lib"], least="19.44", beside=["d3dcompiler_47.dll"]),
        "x86_64-unknown-linux-gnu": Archive(DAWN + "ubuntu-latest-Release.tar.gz", "ac76fac090162dc1ecea5ed0f28a557bb8f49efc47faab01886105ace82b7b64", ["LR_BACKEND=wgpu::BackendType::Vulkan"], ["-ldl", "-lrt"], least="13"),
        "arm64-apple-macos12": Archive(DAWN + "macos-latest-Release.tar.gz", "8d1db80315ab55ad2c61857d1c7ae4c242a9cc67d0639c709a052fc6af3a7bac", *DAWN_ON_MAC),
        "x86_64-apple-macos12": Archive(DAWN + "macos-15-intel-Release.tar.gz", "c1c53665e71413e04c62136f36b3b0fd69691d1d6f5bdca23d453f9885430d28", *DAWN_ON_MAC),
    }, include="*/include", lib="*/lib*", static=True),
}


def headers_of(library, folder):
    """The names for #include, without those that are not here."""
    found = []
    for name in library.headers:
        several = sorted(p.relative_to(folder).as_posix() for p in folder.glob(name)) if "*" in name else [name] * (folder / name).exists()
        found += [h for h in several if h not in library.without and h not in found]
    return found
