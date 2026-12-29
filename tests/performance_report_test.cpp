#include "performance_report.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <unistd.h>

static void require(bool condition, const char * message)
{
    if(!condition) throw std::runtime_error(message);
}

static std::vector<std::vector<std::string>> read_csv(const std::string & path)
{
    std::ifstream input(path);
    require(static_cast<bool>(input), "CSV missing");
    const std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    std::vector<std::vector<std::string>> rows;
    std::vector<std::string> row;
    std::string cell;
    bool quoted = false;
    for(size_t i = 0; i < text.size(); ++i) {
        const char ch = text[i];
        if(ch == '"') {
            if(quoted && i + 1 < text.size() && text[i + 1] == '"') {cell += '"'; ++i;}
            else quoted = !quoted;
        }
        else if(!quoted && (ch == ',' || ch == '\n')) {
            row.push_back(cell);
            cell.clear();
            if(ch == '\n') { rows.push_back(row); row.clear(); }
        }
        else cell += ch;
    }
    require(!quoted && row.empty() && cell.empty(), "Malformed CSV");
    for(const auto & columns : rows) require(columns.size() == 12, "CSV column count");
    return rows;
}

int main()
{
    std::filesystem::path temporary;
    try {
        std::vector<performance::Timing> measured;
        for(int i = 50; i >= 1; --i) {
            performance::Timing t;
            t.inference_ms = i;
            t.detection_ms = i + 5;
            measured.push_back(t);
        }
        const auto summary = performance::summarize(measured);
        require(summary.mean_inference_ms == 25.5, "Mean inference");
        require(summary.mean_detection_ms == 30.5, "Mean detection");
        require(summary.p50_inference_ms == 25.5, "P50 even count");
        require(summary.p95_inference_ms == 48, "P95 nearest rank");
        const auto one = performance::summarize({measured.front()});
        require(one.p50_inference_ms == 50 && one.p95_inference_ms == 50, "One sample");
        const auto odd = performance::summarize({measured[0], measured[2], measured[4]});
        require(odd.p50_inference_ms == 48, "P50 odd count");
        bool rejected = false;
        try { performance::summarize({}); } catch(const std::invalid_argument &) { rejected = true; }
        require(rejected, "Empty samples accepted");
        for(double bad : {-1.0, std::numeric_limits<double>::quiet_NaN(),
                          std::numeric_limits<double>::infinity()}) {
            performance::Timing t;
            t.inference_ms = bad;
            rejected = false;
            try { performance::summarize({t}); } catch(const std::invalid_argument &) { rejected = true; }
            require(rejected, "Invalid timing accepted");
        }

        temporary = std::filesystem::temp_directory_path() /
                     ("lvgl-performance-test-" + std::to_string(getpid()));
        require(std::filesystem::create_directory(temporary), "Test directory already exists");
        std::string first_path;
        const std::string special = "model,\"quoted\"\npath.onnx";
        {
            performance::CsvReport report(temporary.string(), {{"model_path", special}});
            first_path = report.path();
            performance::Timing warm;
            warm.inference_ms = warm.detection_ms = 10000;
            for(unsigned i = 1; i <= 10; ++i) report.sample("warmup", i, warm);
            for(unsigned i = 0; i < measured.size(); ++i) report.sample("measurement", i + 1, measured[i]);
            report.finish("complete", 10, measured);
        }
        const auto rows = read_csv(first_path);
        unsigned warmup_rows = 0, measured_rows = 0, summaries = 0;
        bool escaped = false, mean_correct = false;
        for(const auto & row : rows) {
            if(row[0] == "raw" && row[1] == "warmup") ++warmup_rows;
            if(row[0] == "raw" && row[1] == "measurement") ++measured_rows;
            if(row[0] == "summary") ++summaries;
            if(row[3] == "model_path") escaped = row[4] == special;
            if(row[3] == "mean_inference_ms") mean_correct = std::stod(row[4]) == 25.5;
        }
        require(warmup_rows == 10 && measured_rows == 50, "Raw round counts");
        require(summaries == 4 && mean_correct, "Summary includes warmup or has missing metrics");
        for(const char * metric : {"mean_inference_ms", "mean_end_to_end_ms", "p95_inference_ms", "p50_inference_ms"}) {
            bool found = false;
            for(const auto & row : rows) if(row[0] == "summary" && row[3] == metric) found = true;
            require(found, "Missing summary metric");
        }
        require(escaped, "CSV escaping");
        require(rows.back()[4] == "complete", "Complete status");

        {
            performance::CsvReport partial(temporary.string(), {});
            require(partial.path() != first_path, "CSV overwritten");
            partial.sample("measurement", 1, measured[0]);
            const auto path = partial.path();
            partial.finish("cancelled", 10, {measured[0]});
            require(read_csv(path).back()[4] == "cancelled", "Cancellation status");
        }
        {
            performance::CsvReport empty(temporary.string(), {});
            const auto path = empty.path();
            empty.finish("error", 0, {});
            require(read_csv(path).back()[4] == "error", "Error before measurement");
        }
        std::string unfinished_path;
        {
            performance::CsvReport unfinished(temporary.string(), {});
            unfinished_path = unfinished.path();
            unfinished.sample("warmup", 1, measured[0]);
        }
        std::string last_status;
        for(const auto & row : read_csv(unfinished_path)) if(row[0] == "status") last_status = row[4];
        require(last_status == "running", "Unfinished file marked complete");
        {
            const auto not_directory = temporary / "not-a-directory";
            { std::ofstream file(not_directory); file << "keep"; }
            rejected = false;
            try { performance::CsvReport invalid(not_directory.string(), {}); }
            catch(const std::exception &) { rejected = true; }
            require(rejected, "Invalid report directory accepted");
        }
        std::filesystem::remove_all(temporary);
        std::cout << "PASS: statistics, CSV rows, escaping, unique files, partial status and I/O errors\n";
        return 0;
    }
    catch(const std::exception & e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
