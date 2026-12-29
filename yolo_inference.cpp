#include "yolo_inference.h"
#include "performance_report.h"

#include <onnxruntime_cxx_api.h>
#include <opencv2/core.hpp>
#include <opencv2/core/version.hpp>
#include <opencv2/dnn.hpp>
#include <opencv2/imgproc.hpp>

extern "C" {
#include <libavutil/pixfmt.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {
constexpr int kInputSize = 640;
constexpr float kConfidence = 0.25f;
constexpr float kIou = 0.7f;
constexpr std::size_t kMaxDetections = 300;

const std::array<const char *, YOLO_CLASS_COUNT> kNames = {
    "Early Blight", "Healthy", "Late Blight", "Leaf Miner", "Leaf Mold"
};
const std::array<cv::Scalar, YOLO_CLASS_COUNT> kColors = {
    cv::Scalar(255, 42, 4), cv::Scalar(235, 219, 11),
    cv::Scalar(243, 243, 243), cv::Scalar(183, 223, 0),
    cv::Scalar(104, 31, 17)
};

struct Job {
    std::vector<uint8_t> yuv;
    int width = 0;
    int height = 0;
    bool benchmark = false;
    std::string report_directory;
};

struct Detection {
    cv::Rect2d box;
    float score;
    int class_id;
    int anchor;
};

struct CompletedResult {
    yolo_inference_result_t info{};
    std::vector<uint8_t> pixels;
    performance::Timing timing;
};

using Clock = std::chrono::steady_clock;
double elapsed_ms(Clock::time_point begin, Clock::time_point end)
{
    return std::chrono::duration<double, std::milli>(end - begin).count();
}

void copy_error(char * destination, size_t size, const char * message)
{
    if(destination != nullptr && size != 0) {
        std::snprintf(destination, size, "%s", message);
    }
}

cv::Mat yuv_to_bgr(const Job & job)
{
    cv::Mat image(job.height, job.width, CV_8UC3);
    std::unique_ptr<SwsContext, decltype(&sws_freeContext)> converter(
        sws_getContext(job.width, job.height, AV_PIX_FMT_YUV420P,
                       job.width, job.height, AV_PIX_FMT_BGR24,
                       SWS_BILINEAR, nullptr, nullptr, nullptr),
        sws_freeContext);
    if(!converter) {
        throw std::runtime_error("Cannot create YUV-to-BGR converter");
    }

    if(sws_setColorspaceDetails(converter.get(),
                               sws_getCoefficients(SWS_CS_ITU601), 1,
                               sws_getCoefficients(SWS_CS_ITU601), 1,
                               0, 1 << 16, 1 << 16) < 0) {
        throw std::runtime_error("Cannot configure snapshot colour space");
    }

    const size_t luma = static_cast<size_t>(job.width) * job.height;
    const uint8_t * source[] = {
        job.yuv.data(), job.yuv.data() + luma,
        job.yuv.data() + luma + luma / 4U, nullptr
    };
    const int source_stride[] = {job.width, job.width / 2, job.width / 2, 0};
    uint8_t * destination[] = {image.data, nullptr, nullptr, nullptr};
    const int destination_stride[] = {static_cast<int>(image.step), 0, 0, 0};

    if(sws_scale(converter.get(), source, source_stride, 0, job.height,
                 destination, destination_stride) != job.height) {
        throw std::runtime_error("Cannot convert captured snapshot");
    }
    return image;
}

std::vector<Detection> decode_and_nms(const float * data, int64_t count)
{
    std::array<std::vector<cv::Rect2d>, YOLO_CLASS_COUNT> boxes;
    std::array<std::vector<float>, YOLO_CLASS_COUNT> scores;
    std::array<std::vector<int>, YOLO_CLASS_COUNT> anchors;

    for(int64_t i = 0; i < count; ++i) {
        int best_class = 0;
        float score = data[4 * count + i];
        for(int c = 1; c < YOLO_CLASS_COUNT; ++c) {
            const float candidate = data[(4 + c) * count + i];
            if(candidate > score) {
                score = candidate;
                best_class = c;
            }
        }
        if(!std::isfinite(score) || score <= kConfidence) continue;

        const float cx = data[i], cy = data[count + i];
        const float w = data[2 * count + i], h = data[3 * count + i];
        if(!std::isfinite(cx) || !std::isfinite(cy) ||
           !std::isfinite(w) || !std::isfinite(h) || w <= 0 || h <= 0) continue;

        const float x1 = cx - w * 0.5f, y1 = cy - h * 0.5f;
        const float x2 = cx + w * 0.5f, y2 = cy + h * 0.5f;
        boxes[best_class].emplace_back(x1, y1,
                                       static_cast<double>(x2) - x1,
                                       static_cast<double>(y2) - y1);
        scores[best_class].push_back(score);
        anchors[best_class].push_back(static_cast<int>(i));
    }

    std::vector<Detection> detections;
    for(int c = 0; c < YOLO_CLASS_COUNT; ++c) {
        if(boxes[c].empty()) continue;
        std::vector<int> keep;
        cv::dnn::NMSBoxes(boxes[c], scores[c], kConfidence, kIou, keep);
        for(int i : keep) {
            detections.push_back({boxes[c][i], scores[c][i], c, anchors[c][i]});
        }
    }
    std::sort(detections.begin(), detections.end(),
              [](const Detection & a, const Detection & b) {
                  if(a.score != b.score) return a.score > b.score;
                  return a.anchor < b.anchor;
              });
    if(detections.size() > kMaxDetections) detections.resize(kMaxDetections);
    return detections;
}

void draw_detection(cv::Mat & image, const cv::Rect & box,
                    const Detection & detection)
{
    const auto & color = kColors[detection.class_id];
    const int width = std::max(2, static_cast<int>(std::lround(
        (image.rows + image.cols + image.channels()) * 0.0015)));
    const int thickness = std::max(width - 1, 1);
    const double font_scale = width / 3.0;
    const std::string label = cv::format("%s %.2f", kNames[detection.class_id],
                                        detection.score);

    cv::rectangle(image, box, color, width, cv::LINE_AA);
    int baseline = 0;
    const cv::Size size = cv::getTextSize(label, cv::FONT_HERSHEY_SIMPLEX,
                                         font_scale, thickness, &baseline);
    const int height = size.height + 3;
    const int x = std::clamp(box.x, 0, std::max(0, image.cols - size.width));
    const int y = box.y;
    const bool outside = y >= height;
    cv::rectangle(image, cv::Point(x, outside ? y - height : y),
                   cv::Point(x + size.width, outside ? y : y + height),
                   color, cv::FILLED, cv::LINE_AA);
    const double brightness = .114 * color[0] + .587 * color[1] + .299 * color[2];
    cv::putText(image, label, cv::Point(x, outside ? y - 2 : y + height - 1),
                 cv::FONT_HERSHEY_SIMPLEX, font_scale,
                 brightness > 128 ? cv::Scalar(104, 31, 17)
                                  : cv::Scalar(255, 255, 255),
                 thickness, cv::LINE_AA);
}
} // namespace

struct yolo_inference {
    const std::string model_path;
    const int display_width;
    const int display_height;
    std::mutex mutex;
    std::condition_variable condition;
    std::thread worker;
    std::atomic<bool> stopping{false};
    bool pending = false;
    Job job;
    CompletedResult completed;
    yolo_benchmark_result_t benchmark_completed{};
    yolo_benchmark_progress_t progress{YOLO_BENCHMARK_LOADING, 0, 0};
    yolo_inference_state_t state = YOLO_INFERENCE_IDLE;
    std::string error;

    Ort::Env environment{ORT_LOGGING_LEVEL_WARNING, "lvgl_yolo"};
    Ort::Session session{nullptr};
    Ort::RunOptions run_options{};
    Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(
        OrtArenaAllocator, OrtMemTypeDefault);
    std::string input_name;
    std::string output_name;

    yolo_inference(const char * path, int width, int height)
        : model_path(path), display_width(width), display_height(height)
    {
        worker = std::thread(&yolo_inference::work, this);
    }

    ~yolo_inference()
    {
        stopping.store(true);
        try { run_options.SetTerminate(); } catch(...) {}
        condition.notify_one();
        if(worker.joinable()) worker.join();
    }

    void load_model()
    {
        if(session) return;
        Ort::SessionOptions options;
        options.SetIntraOpNumThreads(4);
        options.SetInterOpNumThreads(1);
        options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
        auto loaded = Ort::Session(environment, model_path.c_str(), options);
        if(loaded.GetInputCount() != 1 || loaded.GetOutputCount() != 1) {
            throw std::runtime_error("Expected one model input and one output");
        }
        const auto type = loaded.GetInputTypeInfo(0);
        const auto info = type.GetTensorTypeAndShapeInfo();
        const std::vector<int64_t> expected{1, 3, kInputSize, kInputSize};
        if(info.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT ||
           info.GetShape() != expected) {
            throw std::runtime_error("Expected FP32 input [1,3,640,640]");
        }
        Ort::AllocatorWithDefaultOptions allocator;
        auto in = loaded.GetInputNameAllocated(0, allocator);
        auto out = loaded.GetOutputNameAllocated(0, allocator);
        input_name = in.get();
        output_name = out.get();
        session = std::move(loaded);
        std::fprintf(stdout, "YOLO: loaded %s (ORT %s, CPU, intra=4)\n",
                     model_path.c_str(), OrtGetApiBase()->GetVersionString());
    }

    CompletedResult infer(const Job & request)
    {
        load_model();
        if(stopping.load()) throw std::runtime_error("Inference cancelled");
        /* Shared single/benchmark timing scope. Loading and queue wait are
         * outside; every round repeats preprocessing, inference and drawing. */
        const auto detection_begin = Clock::now();
        cv::Mat image = yuv_to_bgr(request);
        const float scale = std::min(static_cast<float>(kInputSize) / image.cols,
                                     static_cast<float>(kInputSize) / image.rows);
        const int w = std::max(1, static_cast<int>(std::round(image.cols * scale)));
        const int h = std::max(1, static_cast<int>(std::round(image.rows * scale)));
        const int left = (kInputSize - w) / 2;
        const int top = (kInputSize - h) / 2;
        cv::Mat resized, padded;
        if(w == image.cols && h == image.rows) resized = image;
        else cv::resize(image, resized, cv::Size(w, h), 0, 0, cv::INTER_LINEAR);
        cv::copyMakeBorder(resized, padded, top, kInputSize - h - top,
                           left, kInputSize - w - left, cv::BORDER_CONSTANT,
                           cv::Scalar(114, 114, 114));
        cv::Mat blob = cv::dnn::blobFromImage(padded, 1.0 / 255.0,
            cv::Size(kInputSize, kInputSize), cv::Scalar(), true, false, CV_32F);
        const auto preprocess_end = Clock::now();
        const std::array<int64_t, 4> shape{1, 3, kInputSize, kInputSize};
        auto input = Ort::Value::CreateTensor<float>(memory, blob.ptr<float>(),
            blob.total(), shape.data(), shape.size());
        const char * inputs[]{input_name.c_str()};
        const char * outputs[]{output_name.c_str()};
        if(stopping.load()) throw std::runtime_error("Inference cancelled");
        const auto begin = Clock::now();
        auto values = session.Run(run_options, inputs, &input, 1, outputs, 1);
        const auto end = Clock::now();

        if(values.empty() || !values[0].IsTensor()) {
            throw std::runtime_error("Expected a tensor output");
        }
        const auto info = values[0].GetTensorTypeAndShapeInfo();
        const auto dimensions = info.GetShape();
        if(info.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT ||
           dimensions.size() != 3 || dimensions[0] != 1 ||
           dimensions[1] != 4 + YOLO_CLASS_COUNT || dimensions[2] <= 0) {
            throw std::runtime_error("Expected FP32 output [1,9,N]");
        }
        const auto detections = decode_and_nms(values[0].GetTensorData<float>(),
                                                dimensions[2]);
        const auto postprocess_end = Clock::now();
        CompletedResult result;
        /* Same back-to-front label order as the verified standalone renderer. */
        for(auto it = detections.rbegin(); it != detections.rend(); ++it) {
            const auto & detection = *it;
            ++result.info.class_counts[detection.class_id];
            const double x1 = std::clamp((detection.box.x - left) / scale,
                                         0.0, static_cast<double>(image.cols));
            const double y1 = std::clamp((detection.box.y - top) / scale,
                                         0.0, static_cast<double>(image.rows));
            const double x2 = std::clamp(
                (detection.box.x + detection.box.width - left) / scale,
                0.0, static_cast<double>(image.cols));
            const double y2 = std::clamp(
                (detection.box.y + detection.box.height - top) / scale,
                0.0, static_cast<double>(image.rows));
            const int x = std::clamp(static_cast<int>(std::lround(x1)), 0, image.cols - 1);
            const int y = std::clamp(static_cast<int>(std::lround(y1)), 0, image.rows - 1);
            const int r = std::clamp(static_cast<int>(std::lround(x2)), 0, image.cols - 1);
            const int b = std::clamp(static_cast<int>(std::lround(y2)), 0, image.rows - 1);
            draw_detection(image, cv::Rect(x, y, r - x + 1, b - y + 1), detection);
        }
        cv::Mat display;
        cv::resize(image, display, cv::Size(display_width, display_height),
                    0, 0, cv::INTER_LINEAR);
        result.pixels.resize(static_cast<size_t>(display_width) * display_height * 2U);
        for(int y = 0; y < display_height; ++y) {
            const auto * row = display.ptr<cv::Vec3b>(y);
            for(int x = 0; x < display_width; ++x) {
                const uint16_t pixel = static_cast<uint16_t>(
                    ((row[x][2] >> 3) << 11) |
                    ((row[x][1] >> 2) << 5) | (row[x][0] >> 3));
                const size_t offset = (static_cast<size_t>(y) * display_width + x) * 2U;
                result.pixels[offset] = static_cast<uint8_t>(pixel & 0xffU);
                result.pixels[offset + 1] = static_cast<uint8_t>(pixel >> 8);
            }
        }
        const auto detection_end = Clock::now();
        result.timing = {elapsed_ms(detection_begin, preprocess_end),
                         elapsed_ms(preprocess_end, begin), elapsed_ms(begin, end),
                         elapsed_ms(end, postprocess_end),
                         elapsed_ms(postprocess_end, detection_end),
                         elapsed_ms(detection_begin, detection_end)};
        result.info.detection_ms = result.timing.detection_ms;
        return result;
    }

    void benchmark_progress(yolo_benchmark_phase_t phase, uint32_t done, uint32_t total)
    {
        std::lock_guard<std::mutex> guard(mutex);
        progress = {phase, done, total};
    }

    yolo_benchmark_result_t benchmark(const Job & request)
    {
        performance::CsvReport report(request.report_directory, {
            {"model_path", model_path},
            {"onnxruntime_version", OrtGetApiBase()->GetVersionString()},
            {"opencv_version", CV_VERSION}, {"execution_provider", "CPU"},
            {"opencv_num_threads", std::to_string(cv::getNumThreads())},
            {"intra_op_num_threads", "4"}, {"inter_op_num_threads", "1"},
            {"capture_width", std::to_string(request.width)},
            {"capture_height", std::to_string(request.height)},
            {"input_shape", "1x3x640x640"}, {"input_type", "FP32"},
            {"display_width", std::to_string(display_width)},
            {"display_height", std::to_string(display_height)},
            {"confidence_threshold", "0.25"}, {"iou_threshold", "0.7"},
            {"warmup_requested", std::to_string(YOLO_BENCHMARK_WARMUP_ROUNDS)},
            {"measurement_requested", std::to_string(YOLO_BENCHMARK_TEST_ROUNDS)},
            {"frame_policy", "same frozen YUV420P frame; full pipeline repeated"},
            {"clock", "std::chrono::steady_clock"},
            {"inference_scope", "synchronous Ort::Session::Run only"},
            {"detection_scope", "YUV conversion through finished annotated RGB565 image"},
            {"excluded", "model loading; acquisition; queue; GUI refresh; CSV I/O"},
            {"p95_method", "nearest rank: sorted[ceil(0.95*N)-1]"},
            {"p50_method", "median; average middle pair for even N"}
        });
        std::vector<performance::Timing> measured;
        measured.reserve(YOLO_BENCHMARK_TEST_ROUNDS);
        unsigned warmed = 0;
        std::fprintf(stdout, "YOLO: benchmark CSV %s\n", report.path().c_str());
        try {
            if(report.path().size() >= YOLO_REPORT_PATH_SIZE) {
                throw std::runtime_error("CSV path is too long");
            }
            benchmark_progress(YOLO_BENCHMARK_LOADING, 0, 0);
            load_model();
            for(unsigned i = 0; i < YOLO_BENCHMARK_WARMUP_ROUNDS; ++i) {
                benchmark_progress(YOLO_BENCHMARK_WARMUP, i, YOLO_BENCHMARK_WARMUP_ROUNDS);
                auto result = infer(request);
                report.sample("warmup", i + 1, result.timing);
                ++warmed;
                benchmark_progress(YOLO_BENCHMARK_WARMUP, warmed, YOLO_BENCHMARK_WARMUP_ROUNDS);
            }
            for(unsigned i = 0; i < YOLO_BENCHMARK_TEST_ROUNDS; ++i) {
                benchmark_progress(YOLO_BENCHMARK_MEASURING, i, YOLO_BENCHMARK_TEST_ROUNDS);
                auto result = infer(request);
                report.sample("measurement", i + 1, result.timing);
                measured.push_back(result.timing);
                benchmark_progress(YOLO_BENCHMARK_MEASURING, i + 1, YOLO_BENCHMARK_TEST_ROUNDS);
            }
            if(stopping.load()) throw std::runtime_error("Benchmark cancelled");
            benchmark_progress(YOLO_BENCHMARK_SAVING, YOLO_BENCHMARK_TEST_ROUNDS,
                                YOLO_BENCHMARK_TEST_ROUNDS);
            const auto summary = performance::summarize(measured);
            report.finish("complete", warmed, measured);
            yolo_benchmark_result_t result{};
            result.mean_inference_ms = summary.mean_inference_ms;
            copy_error(result.csv_path, sizeof(result.csv_path), report.path().c_str());
            return result;
        }
        catch(...) {
            try { report.finish(stopping.load() ? "cancelled" : "error", warmed, measured); }
            catch(const std::exception & e) {
                std::fprintf(stderr, "YOLO: cannot finalize partial CSV: %s\n", e.what());
            }
            throw;
        }
    }

    void work()
    {
        while(true) {
            Job request;
            {
                std::unique_lock<std::mutex> guard(mutex);
                condition.wait(guard, [this] { return pending || stopping.load(); });
                if(stopping.load()) return;
                request = std::move(job);
                pending = false;
            }
            try {
                if(request.benchmark) {
                    auto result = benchmark(request);
                    std::lock_guard<std::mutex> guard(mutex);
                    if(stopping.load()) return;
                    benchmark_completed = result;
                    state = YOLO_INFERENCE_BENCHMARK_READY;
                }
                else {
                    auto result = infer(request);
                    std::lock_guard<std::mutex> guard(mutex);
                    if(stopping.load()) return;
                    completed = std::move(result);
                    state = YOLO_INFERENCE_RESULT_READY;
                }
            }
            catch(const std::exception & exception) {
                std::lock_guard<std::mutex> guard(mutex);
                if(stopping.load()) return;
                error = exception.what();
                state = YOLO_INFERENCE_ERROR;
                std::fprintf(stderr, "YOLO: %s\n", error.c_str());
            }
            catch(...) {
                std::lock_guard<std::mutex> guard(mutex);
                if(stopping.load()) return;
                error = "Unknown inference error";
                state = YOLO_INFERENCE_ERROR;
            }
        }
    }
};

extern "C" yolo_inference_t * yolo_inference_create(
    const char * model_path, uint16_t display_width, uint16_t display_height,
    char * error, size_t error_size)
{
    copy_error(error, error_size, "");
    if(model_path == nullptr || model_path[0] == '\0' ||
       display_width == 0 || display_height == 0) {
        copy_error(error, error_size, "Invalid inference configuration");
        return nullptr;
    }
    try { return new yolo_inference(model_path, display_width, display_height); }
    catch(const std::exception & exception) {
        copy_error(error, error_size, exception.what());
    }
    catch(...) { copy_error(error, error_size, "Cannot create inference worker"); }
    return nullptr;
}

static bool submit_frame(
    yolo_inference_t * inference, const uint8_t * data, uint16_t width,
    uint16_t height, size_t data_size, bool benchmark, const char * report_directory)
{
    if(inference == nullptr || data == nullptr || width == 0 || height == 0 ||
       (width & 1U) != 0 || (height & 1U) != 0 ||
       data_size != static_cast<size_t>(width) * height * 3U / 2U) return false;
    try {
        std::lock_guard<std::mutex> guard(inference->mutex);
        if(inference->stopping.load() || inference->state == YOLO_INFERENCE_BUSY ||
           inference->state == YOLO_INFERENCE_RESULT_READY ||
           inference->state == YOLO_INFERENCE_BENCHMARK_READY) return false;
        Job request;
        request.yuv.assign(data, data + data_size);
        request.width = width;
        request.height = height;
        request.benchmark = benchmark;
        request.report_directory = report_directory != nullptr && report_directory[0] != '\0'
                                     ? report_directory : "reports/performance";
        inference->job = std::move(request);
        inference->error.clear();
        inference->state = YOLO_INFERENCE_BUSY;
        inference->progress = {YOLO_BENCHMARK_LOADING, 0, 0};
        inference->pending = true;
        inference->condition.notify_one();
        return true;
    }
    catch(const std::exception & exception) {
        std::lock_guard<std::mutex> guard(inference->mutex);
        inference->error = exception.what();
        inference->state = YOLO_INFERENCE_ERROR;
        return false;
    }
    catch(...) { return false; }
}

extern "C" bool yolo_inference_submit_yuv420(
    yolo_inference_t * inference, const uint8_t * data, uint16_t width,
    uint16_t height, size_t data_size)
{
    return submit_frame(inference, data, width, height, data_size, false, nullptr);
}

extern "C" bool yolo_inference_submit_benchmark_yuv420(
    yolo_inference_t * inference, const uint8_t * data, uint16_t width,
    uint16_t height, size_t data_size, const char * report_directory)
{
    return submit_frame(inference, data, width, height, data_size, true, report_directory);
}

extern "C" bool yolo_inference_get_benchmark_progress(
    yolo_inference_t * inference, yolo_benchmark_progress_t * progress)
{
    if(inference == nullptr || progress == nullptr) return false;
    std::lock_guard<std::mutex> guard(inference->mutex);
    *progress = inference->progress;
    return true;
}

extern "C" bool yolo_inference_take_benchmark_result(
    yolo_inference_t * inference, yolo_benchmark_result_t * result)
{
    if(inference == nullptr || result == nullptr) return false;
    std::lock_guard<std::mutex> guard(inference->mutex);
    if(inference->state != YOLO_INFERENCE_BENCHMARK_READY) return false;
    *result = inference->benchmark_completed;
    inference->state = YOLO_INFERENCE_IDLE;
    return true;
}

extern "C" yolo_inference_state_t yolo_inference_get_state(yolo_inference_t * inference)
{
    if(inference == nullptr) return YOLO_INFERENCE_ERROR;
    std::lock_guard<std::mutex> guard(inference->mutex);
    return inference->state;
}

extern "C" bool yolo_inference_take_result(
    yolo_inference_t * inference, yolo_inference_result_t * result,
    uint8_t * pixels, size_t pixels_size)
{
    if(inference == nullptr || result == nullptr || pixels == nullptr) return false;
    std::lock_guard<std::mutex> guard(inference->mutex);
    if(inference->state != YOLO_INFERENCE_RESULT_READY ||
       pixels_size != inference->completed.pixels.size()) return false;
    std::memcpy(pixels, inference->completed.pixels.data(), pixels_size);
    *result = inference->completed.info;
    inference->state = YOLO_INFERENCE_IDLE;
    return true;
}

extern "C" void yolo_inference_get_error(
    yolo_inference_t * inference, char * error, size_t error_size)
{
    if(inference == nullptr) {
        copy_error(error, error_size, "Inference worker not available");
        return;
    }
    std::lock_guard<std::mutex> guard(inference->mutex);
    copy_error(error, error_size, inference->error.c_str());
}

extern "C" void yolo_inference_destroy(yolo_inference_t * inference)
{
    delete inference;
}
