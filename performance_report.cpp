#include "performance_report.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <filesystem>
#include <iomanip>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <unistd.h>

namespace performance {
namespace {
std::string number(double value)
{
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::fixed << std::setprecision(6) << value;
    return stream.str();
}

void validate(const Timing & t)
{
    for(double value : {t.preprocess_ms, t.tensor_ms, t.inference_ms,
                        t.postprocess_ms, t.render_ms, t.detection_ms}) {
        if(!std::isfinite(value) || value < 0) {
            throw std::invalid_argument("Invalid performance sample");
        }
    }
}
} // namespace

Summary summarize(const std::vector<Timing> & measured)
{
    if(measured.empty()) throw std::invalid_argument("No measured samples");
    std::vector<double> inference;
    long double sum_inference = 0, sum_detection = 0;
    for(const auto & timing : measured) {
        validate(timing);
        inference.push_back(timing.inference_ms);
        sum_inference += timing.inference_ms;
        sum_detection += timing.detection_ms;
    }
    std::sort(inference.begin(), inference.end());
    const size_t n = inference.size();
    const double median = n % 2 ? inference[n / 2]
                               : inference[n / 2 - 1] / 2 + inference[n / 2] / 2;
    const size_t p95_index = static_cast<size_t>(std::ceil(0.95 * n)) - 1;
    return {static_cast<double>(sum_inference / n),
            static_cast<double>(sum_detection / n), inference[p95_index], median};
}

CsvReport::CsvReport(const std::string & directory,
                     const std::vector<std::pair<std::string, std::string>> & metadata)
{
    const auto root = std::filesystem::absolute(directory);
    std::filesystem::create_directories(root);
    const std::time_t now = std::time(nullptr);
    std::tm utc{};
    gmtime_r(&now, &utc);
    char timestamp[32];
    std::strftime(timestamp, sizeof(timestamp), "%Y%m%d_%H%M%S", &utc);
    static std::atomic<unsigned> sequence{0};
    int fd = -1;
    for(unsigned attempt = 0; attempt < 100; ++attempt) {
        path_ = (root / (std::string("performance_") + timestamp + "_" +
            std::to_string(getpid()) + "_" + std::to_string(sequence++) + ".csv")).string();
        fd = open(path_.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
        if(fd >= 0) break;
        if(errno != EEXIST) throw std::runtime_error("Cannot create CSV: " + path_ + ": " + std::strerror(errno));
    }
    if(fd < 0) throw std::runtime_error("Cannot allocate a unique CSV filename");
    file_ = fdopen(fd, "w");
    if(file_ == nullptr) {
        close(fd);
        throw std::runtime_error("Cannot open CSV stream: " + path_);
    }
    try {
        row({"record_type", "phase", "round", "metric", "value", "unit",
             "preprocess_ms", "tensor_ms", "inference_ms", "postprocess_ms",
             "render_ms", "detection_ms"});
        row({"metadata", "", "", "schema_version", "1", "", "", "", "", "", "", ""});
        row({"metadata", "", "", "started_utc", timestamp, "UTC", "", "", "", "", "", ""});
        for(const auto & item : metadata) {
            row({"metadata", "", "", item.first, item.second, "", "", "", "", "", "", ""});
        }
        row({"status", "", "", "status", "running", "", "", "", "", "", "", ""});
    }
    catch(...) {
        std::fclose(file_);
        file_ = nullptr;
        throw;
    }
}

CsvReport::~CsvReport()
{
    if(file_ != nullptr) std::fclose(file_);
}

void CsvReport::row(const std::vector<std::string> & cells)
{
    if(file_ == nullptr) throw std::runtime_error("CSV is already closed");
    std::string line;
    for(size_t i = 0; i < cells.size(); ++i) {
        if(i) line += ',';
        line += '"';
        for(char ch : cells[i]) {
            if(ch == '"') line += '"';
            line += ch;
        }
        line += '"';
    }
    line += '\n';
    if(std::fwrite(line.data(), 1, line.size(), file_) != line.size() ||
       std::fflush(file_) != 0) {
        throw std::runtime_error("CSV write failed: " + path_);
    }
}

void CsvReport::sample(const char * phase, unsigned round, const Timing & t)
{
    validate(t);
    row({"raw", phase, std::to_string(round), "", "", "ms",
         number(t.preprocess_ms), number(t.tensor_ms), number(t.inference_ms),
         number(t.postprocess_ms), number(t.render_ms), number(t.detection_ms)});
}

void CsvReport::finish(const char * status, unsigned warmups_completed,
                        const std::vector<Timing> & measured)
{
    row({"metadata", "", "", "warmup_completed", std::to_string(warmups_completed), "round", "", "", "", "", "", ""});
    row({"metadata", "", "", "measurement_completed", std::to_string(measured.size()), "round", "", "", "", "", "", ""});
    if(!measured.empty()) {
        const auto s = summarize(measured);
        for(const auto & item : std::vector<std::pair<std::string, double>>{
                {"mean_inference_ms", s.mean_inference_ms},
                {"mean_end_to_end_ms", s.mean_detection_ms},
                {"p95_inference_ms", s.p95_inference_ms},
                {"p50_inference_ms", s.p50_inference_ms}}) {
            row({"summary", "measurement", "", item.first, number(item.second), "ms", "", "", "", "", "", ""});
        }
    }
    row({"status", "", "", "status", status, "", "", "", "", "", "", ""});
    std::FILE * closing = file_;
    file_ = nullptr;
    if(std::fclose(closing) != 0) throw std::runtime_error("CSV close failed: " + path_);
}
} // namespace performance
