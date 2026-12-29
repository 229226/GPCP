// Replay a GPCP MEM trace (from tb_soc --trace mem) through Ramulator 2.
//
// Usage:
//   replay_mem_trace <ramulator_config.yaml> <mem_trace> [max_drain_cycles]
//
// The config must use the External frontend. The program preserves the issue
// cycle of each AXI transaction (in SoC cycles), splits each burst into
// Ramulator transactions of get_tx_bytes(), and ticks the memory system at the
// configured DDR/SoC clock ratio. It prints read/write latency percentiles in
// both DRAM and SoC cycles, plus a first-order serialized excess-latency sum.
//
// This is a trace-driven reference model: the RTL trace is not re-executed with
// stalls, so it measures the DDR subsystem cost for the *same* access stream.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include <ramulator/base/config.h>
#include <ramulator/base/factory.h>
#include <ramulator/base/request.h>
#include <ramulator/frontend/i_frontend.h>
#include <ramulator/memory_system/i_memory_system.h>

namespace {

struct RequestSpec {
    bool write = false;
    int master = 0;      // 0 = CPU, 1 = CGRA
    long long issue = 0; // SoC cycle
    uint64_t addr = 0;
    int bytes = 0;
};

struct Result {
    long long arrive = -1; // DRAM cycles
    long long depart = -1; // DRAM cycles
    bool write = false;
    int bytes = 0;
};

double percentile(std::vector<double> v, double p) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    size_t idx = static_cast<size_t>(std::floor(p * (v.size() - 1)));
    return v[idx];
}

void print_soc_stats(const char* label, const std::vector<double>& lat_soc, int64_t bytes) {
    if (lat_soc.empty()) {
        std::printf("%s count=0\n", label);
        return;
    }
    double sum = 0.0;
    for (double x : lat_soc) sum += x;
    std::printf("%s count=%zu bytes=%lld avg_soc=%.2f p50_soc=%.1f p95_soc=%.1f "
                "p99_soc=%.1f max_soc=%.1f\n",
                label, lat_soc.size(), static_cast<long long>(bytes),
                sum / lat_soc.size(),
                percentile(lat_soc, 0.50), percentile(lat_soc, 0.95),
                percentile(lat_soc, 0.99), *std::max_element(lat_soc.begin(), lat_soc.end()));
}

void print_stats(const char* label, const std::vector<double>& lat_soc,
                 const std::vector<double>& lat_dram, int64_t bytes) {
    if (lat_soc.empty()) {
        std::printf("%s count=0\n", label);
        return;
    }
    double sum = 0.0, sum_dram = 0.0;
    for (double x : lat_soc) sum += x;
    for (double x : lat_dram) sum_dram += x;
    std::printf("%s count=%zu bytes=%lld avg_soc=%.2f avg_dram=%.2f "
                "p50_soc=%.1f p95_soc=%.1f p99_soc=%.1f max_soc=%.1f\n",
                label, lat_soc.size(), static_cast<long long>(bytes),
                sum / lat_soc.size(), sum_dram / lat_dram.size(),
                percentile(lat_soc, 0.50), percentile(lat_soc, 0.95),
                percentile(lat_soc, 0.99), *std::max_element(lat_soc.begin(), lat_soc.end()));
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s <ramulator_config.yaml> <mem_trace> [max_drain_cycles]\n", argv[0]);
        return 2;
    }
    long long max_drain = (argc > 3) ? std::atoll(argv[3]) : 200000;

    std::ifstream in(argv[2]);
    if (!in) {
        std::fprintf(stderr, "cannot open trace %s\n", argv[2]);
        return 2;
    }

    std::vector<RequestSpec> specs;
    std::string line;
    long long first_cycle = -1, last_cycle = -1;
    int parse_errors = 0;
    while (std::getline(in, line)) {
        char kind[8] = {0}, master[8] = {0};
        long long cyc = 0;
        unsigned long long addr = 0;
        int beats = 0, size = 0;
        int n = std::sscanf(line.c_str(),
                            "MEM kind=%7s master=%7s cyc=%lld addr=%llx beats=%d size=%d",
                            kind, master, &cyc, &addr, &beats, &size);
        if (n != 6) {
            if (!line.empty() && line[0] != '#') parse_errors++;
            continue;
        }
        RequestSpec s;
        s.write = (std::string(kind) == "wr");
        s.master = (std::string(master) == "cgra") ? 1 : 0;
        s.issue = cyc;
        s.addr = addr;
        s.bytes = beats * (1 << size);
        if (s.bytes <= 0) continue;
        specs.push_back(s);
        if (first_cycle < 0 || cyc < first_cycle) first_cycle = cyc;
        if (cyc > last_cycle) last_cycle = cyc;
    }
    if (specs.empty()) {
        std::fprintf(stderr, "no MEM transactions parsed (errors=%d)\n", parse_errors);
        return 2;
    }

    auto config = Ramulator::Config::parse_config_file(argv[1]);
    std::unique_ptr<Ramulator::IFrontEnd> frontend(Ramulator::Factory::create_frontend(config));
    std::unique_ptr<Ramulator::IMemorySystem> memory(Ramulator::Factory::create_memory_system(config));
    if (!frontend || !memory) {
        std::fprintf(stderr, "failed to create Ramulator frontend/memory system\n");
        return 2;
    }
    frontend->connect_memory_system(memory.get());
    memory->connect_frontend(frontend.get());

    const int fe_ratio = frontend->get_clock_ratio();   // SoC/memory ratio numerator
    const int mem_ratio = memory->get_clock_ratio();    // memory/SoC ratio denominator
    const int tx_bytes = memory->get_tx_bytes();
    if (fe_ratio <= 0 || mem_ratio <= 0 || tx_bytes <= 0) {
        std::fprintf(stderr, "bad clock ratio or tx bytes (fe=%d mem=%d tx=%d)\n",
                     fe_ratio, mem_ratio, tx_bytes);
        return 2;
    }

    // Expand each AXI burst into 64B (or configured tx_bytes) requests.
    std::vector<RequestSpec> reqs;
    for (const auto& s : specs) {
        for (int off = 0; off < s.bytes; off += tx_bytes) {
            RequestSpec r = s;
            r.addr = s.addr + static_cast<uint64_t>(off);
            r.bytes = std::min(tx_bytes, s.bytes - off);
            // consecutive 64B chunks are issued on consecutive SoC cycles
            r.issue = s.issue + off / tx_bytes;
            reqs.push_back(r);
        }
    }

    std::vector<Result> results(reqs.size());
    size_t next = 0;
    size_t completed = 0;
    long long cycle = first_cycle;
    long long mem_acc = 0;
    long long cycles_run = 0;
    long long mem_cycle = 0; // DRAM cycles already ticked (for write completion stamp)

    while (cycle <= last_cycle + max_drain && completed < reqs.size()) {
        // Issue at most one AXI transaction per SoC cycle; retry if queue full.
        if (next < reqs.size() && reqs[next].issue <= cycle) {
            const size_t idx = next;
            const bool accepted = frontend->receive_external_requests(
                reqs[idx].write ? Ramulator::Request::Type::Write : Ramulator::Request::Type::Read,
                reqs[idx].addr, reqs[idx].master,
                [&results, &completed, &mem_cycle, idx](Ramulator::Request& req) {
                    results[idx].arrive = req.arrive;
                    // Ramulator writes call the callback at retire time but
                    // leave depart=-1; stamp them with the current DRAM cycle.
                    // DDR4_3200AA: nCWL(16)+nBL(4)=20 DRAM cycles from WR issue
                    // to data completion; Ramulator's write callback fires at
                    // retire, so add the data-drain latency explicitly.
                    constexpr long long WRITE_DATA_LAT_DRAM = 20;
                    results[idx].depart = (req.type_id == Ramulator::Request::Type::Write)
                                              ? mem_cycle + WRITE_DATA_LAT_DRAM
                                              : req.depart;
                    results[idx].write = (req.type_id == Ramulator::Request::Type::Write);
                    results[idx].bytes = req.size_bytes;
                    completed++;
                },
                reqs[idx].bytes);
            if (accepted) next++;
        }

        // Advance the DRAM clock: mem_ratio DRAM ticks per fe_ratio SoC ticks.
        mem_acc += mem_ratio;
        while (mem_acc >= fe_ratio) {
            memory->tick();
            mem_acc -= fe_ratio;
            mem_cycle++;
        }
        cycle++;
        cycles_run++;
    }

    memory->finalize();
    frontend->finalize();

    std::vector<double> rd_soc, wr_soc, rd_dram, wr_dram;
    std::vector<double> cpu_rd_soc, cpu_wr_soc, cgra_rd_soc, cgra_wr_soc;
    int64_t rd_bytes = 0, wr_bytes = 0;
    int64_t cpu_bytes = 0, cgra_bytes = 0;
    int64_t cpu_rd_bytes = 0, cpu_wr_bytes = 0, cgra_rd_bytes = 0, cgra_wr_bytes = 0;
    std::map<int, std::vector<double>> rd_by_size, wr_by_size;
    double serial_excess = 0.0;
    for (size_t i = 0; i < results.size(); ++i) {
        const auto& r = results[i];
        if (r.arrive < 0 || r.depart < r.arrive) continue;
        const double lat_dram = static_cast<double>(r.depart - r.arrive);
        const double lat_soc = lat_dram * static_cast<double>(fe_ratio) / static_cast<double>(mem_ratio);
        const int req_bytes = reqs[i].bytes;
        const double ideal_soc = static_cast<double>(req_bytes) / 8.0;
        if (lat_soc > ideal_soc) serial_excess += lat_soc - ideal_soc;
        if (reqs[i].write) {
            wr_soc.push_back(lat_soc); wr_dram.push_back(lat_dram); wr_bytes += req_bytes;
            wr_by_size[req_bytes].push_back(lat_soc);
        } else {
            rd_soc.push_back(lat_soc); rd_dram.push_back(lat_dram); rd_bytes += req_bytes;
            rd_by_size[req_bytes].push_back(lat_soc);
        }
        if (reqs[i].master == 0) {
            cpu_bytes += req_bytes;
            if (reqs[i].write) { cpu_wr_bytes += req_bytes; cpu_wr_soc.push_back(lat_soc); }
            else               { cpu_rd_bytes += req_bytes; cpu_rd_soc.push_back(lat_soc); }
        } else {
            cgra_bytes += req_bytes;
            if (reqs[i].write) { cgra_wr_bytes += req_bytes; cgra_wr_soc.push_back(lat_soc); }
            else               { cgra_rd_bytes += req_bytes; cgra_rd_soc.push_back(lat_soc); }
        }
    }

    std::printf("MEMTRACE txns=%zu reqs=%zu bytes=%lld span_soc=%lld first=%lld last=%lld "
                "fe_ratio=%d mem_ratio=%d tx_bytes=%d drain=%lld\n",
                specs.size(), reqs.size(), static_cast<long long>(rd_bytes + wr_bytes),
                last_cycle - first_cycle, first_cycle, last_cycle,
                fe_ratio, mem_ratio, tx_bytes, cycles_run);
    print_stats("READ", rd_soc, rd_dram, rd_bytes);
    print_stats("WRITE", wr_soc, wr_dram, wr_bytes);
    for (auto& kv : rd_by_size) {
        char label[32];
        std::snprintf(label, sizeof(label), "READ_%dB", kv.first);
        print_soc_stats(label, kv.second, static_cast<int64_t>(kv.first) * kv.second.size());
    }
    for (auto& kv : wr_by_size) {
        char label[32];
        std::snprintf(label, sizeof(label), "WRITE_%dB", kv.first);
        print_soc_stats(label, kv.second, static_cast<int64_t>(kv.first) * kv.second.size());
    }
    print_soc_stats("CPU_READ", cpu_rd_soc, cpu_rd_bytes);
    print_soc_stats("CPU_WRITE", cpu_wr_soc, cpu_wr_bytes);
    print_soc_stats("CGRA_READ", cgra_rd_soc, cgra_rd_bytes);
    print_soc_stats("CGRA_WRITE", cgra_wr_soc, cgra_wr_bytes);
    std::printf("BYTES cpu=%lld cgra=%lld\n",
                static_cast<long long>(cpu_bytes), static_cast<long long>(cgra_bytes));
    std::printf("SERIAL_EXCESS_SOC_CYCLES=%.1f (sum of per-request latency, not wall-clock)\n", serial_excess);
    if (parse_errors) std::fprintf(stderr, "parse_errors=%d\n", parse_errors);
    return 0;
}
