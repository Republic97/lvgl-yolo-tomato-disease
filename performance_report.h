#ifndef PERFORMANCE_REPORT_H
#define PERFORMANCE_REPORT_H

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace performance {

struct Timing {
    double preprocess_ms = 0;
    double tensor_ms = 0;
    double inference_ms = 0;
    double postprocess_ms = 0;
    double render_ms = 0;
    double detection_ms = 0;
};

struct Summary {
    double mean_inference_ms;
    double mean_detection_ms;
    double p95_inference_ms;
    double p50_inference_ms;
};

/* P50 is the median (middle pair averaged for even N).
 * P95 uses nearest rank: sorted[ceil(0.95 * N) - 1]. */
Summary summarize(const std::vector<Timing> & measured);

class CsvReport {
public:
    CsvReport(const std::string & directory,
              const std::vector<std::pair<std::string, std::string>> & metadata);
    ~CsvReport();
    CsvReport(const CsvReport &) = delete;
    CsvReport & operator=(const CsvReport &) = delete;

    const std::string & path() const { return path_; }
    void sample(const char * phase, unsigned round, const Timing & timing);
    /* Summaries use measured samples only, never warmup rows.
     * The status may be complete, cancelled or error. Closes the file. */
    void finish(const char * status, unsigned warmups_completed,
                const std::vector<Timing> & measured);

private:
    std::FILE * file_ = nullptr;
    std::string path_;
    void row(const std::vector<std::string> & cells);
};

} // namespace performance
#endif
