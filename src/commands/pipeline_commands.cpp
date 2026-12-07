#include <algorithm>
#include <array>
#include <thread>
#include <optional>
#include <chrono>
#include <atomic>
#include <cmath>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <CLI/CLI.hpp>
#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include "commands/command.hpp"
#include "commands/run_report.hpp"
#include "commands/watch.hpp"
#include "io/temp_file.hpp"
#include "io/npy.hpp"
#include "io/npy_audio.hpp"
#include "pipeline/npz_values.hpp"
#include "python/form.hpp"
#include "python/script.hpp"
#include "pipeline/sweep.hpp"
#include "svg/svg.hpp"
#include "i18n/i18n.hpp"
#include "io/wav.hpp"
#include "pipeline/executor.hpp"
#include "pipeline/graph.hpp"
#include "pipeline/layout.hpp"
#include "pipeline/docs.hpp"
#include "pipeline/migrate.hpp"
#include "pipeline/flatten.hpp"
#include "pipeline/probe_files.hpp"
#include "pipeline/report_fields.hpp"
#include "pipeline/user_blocks.hpp"
#include "pipeline/sig.hpp"
#include "theory/cards.hpp"
#include "theory/pipeline_cards.hpp"
#include "theory/sections.hpp"
#include "theory/user_card.hpp"

namespace signals::cli {
namespace {

std::atomic<core::CancelToken*> g_cancel{nullptr};

extern "C" void stop_on_interrupt(int) {
    stop_watching();
    if (auto* token = g_cancel.load()) token->cancel();
}

extern "C" void cancel_on_interrupt(int) {
    if (auto* token = g_cancel.load()) token->cancel();
}

int sig_error(std::ostream& err, const std::filesystem::path& file, const pipeline::SigError& e) {
    std::string where = file.string();
    if (e.line > 0) where += ":" + std::to_string(e.line);
    if (e.column > 0) where += ":" + std::to_string(e.column);
    err << fmt::format(fmt::runtime(tr("error.line")), fmt::arg("message", where + ": " + e.message)) << '\n';
    return 1;
}

void note_migration(std::ostream& err, const std::filesystem::path& file, const pipeline::Loaded& loaded) {
    const auto u = file.filename().u8string();
    for (const auto& w : loaded.warnings) err << std::string{u.begin(), u.end()} << ": " << w << '\n';
    if (loaded.from_version >= pipeline::kSigVersion) return;
    err << fmt::format(fmt::runtime(tr("cli.run.migrated")), fmt::arg("file", std::string{u.begin(), u.end()}), fmt::arg("from", loaded.from_version),
                       fmt::arg("to", pipeline::kSigVersion), fmt::arg("count", loaded.notes.size()))
        << '\n';
}

bool nothing_written(std::string_view text) {
    std::size_t at = 0;
    while (at < text.size()) {
        const auto end = std::min(text.find('\n', at), text.size());
        const auto line = text.substr(at, end - at);
        const auto first = line.find_first_not_of(" \t\r\xEF\xBB\xBF");
        if (first != std::string_view::npos && line[first] != '#') return false;
        at = end + 1;
    }
    return true;
}

std::optional<pipeline::Loaded> load(const std::filesystem::path& file, std::ostream& err) {
    std::ifstream in{file, std::ios::binary};
    if (!in) {
        report_error(err, {core::Errc::io_error, fmt::format(fmt::runtime(tr("pipeline.cli.cannot_read")), fmt::arg("path", file.string()))});
        return std::nullopt;
    }
    const std::string text{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
    auto loaded = pipeline::load_sig(text, {std::filesystem::absolute(file).parent_path()});
    if (!loaded) {
        sig_error(err, file, loaded.error());
        return std::nullopt;
    }
    note_migration(err, file, *loaded);
    return std::move(*loaded);
}

constexpr std::size_t kListedFrames = 64;

nlohmann::json shape_json(const std::vector<pipeline::OutputShape>& shapes) {
    auto out = nlohmann::json::array();
    for (const auto& s : shapes)
        out.push_back({{"kind", std::string{pipeline::to_string(s.type)}}, {"channels", s.channels}, {"frames", s.frames}, {"rate", s.rate}});
    return out;
}

std::size_t columns(const std::string& s) {
    return static_cast<std::size_t>(std::count_if(s.begin(), s.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}

std::string shape_text(const std::vector<pipeline::OutputShape>& shapes) {
    std::string out;
    for (const auto& s : shapes) {
        const bool sized = s.type == pipeline::PortType::signal || s.type == pipeline::PortType::coeffs;
        out += (out.empty() ? "" : ", ") + (sized ? fmt::format("{}×{}", s.channels, s.frames) : std::string{pipeline::to_string(s.type)});
    }
    return out;
}

nlohmann::json summary(const pipeline::Value& v, std::optional<std::size_t> listed = std::nullopt) {
    using namespace pipeline;
    nlohmann::json j{{"kind", std::string{to_string(type_of(v))}}};
    if (const auto* a = std::get_if<core::AudioBuffer>(&v)) {
        double energy = 0, peak = 0;
        for (const auto& c : a->channels)
            for (const double x : c) {
                energy += x * x;
                peak = std::max(peak, std::abs(x));
            }
        j["channels"] = a->channels.size();
        j["length"] = a->frames();
        j["rate"] = a->sample_rate;
        j["energy"] = energy;
        j["peak"] = peak;
        if (!listed && a->frames() <= kListedFrames) j["values"] = a->channels;
        if (listed && *listed > 0) {
            auto values = nlohmann::json::array();
            for (const auto& c : a->channels) values.push_back(std::vector<double>(c.begin(), c.begin() + static_cast<std::ptrdiff_t>(std::min(*listed, c.size()))));
            j["values"] = std::move(values);
            j["values_cut"] = *listed < a->frames();
        }
    } else if (const auto* c = std::get_if<Coeffs>(&v)) {
        std::size_t total = 0;
        for (const auto& ch : c->channels)
            for (const auto& b : ch.bands) total += b.size();
        j["channels"] = c->channels.size();
        j["levels"] = c->levels();
        j["length"] = total;
        j["wavelet"] = c->wavelet;
        j["bands"] = nlohmann::json::array();
        for (std::size_t b = 0; !c->channels.empty() && b < c->channels.front().bands.size(); ++b) {
            std::size_t length = 0;
            double energy = 0;
            for (const auto& ch : c->channels) {
                length += ch.bands[b].size();
                for (const double x : ch.bands[b]) energy += x * x;
            }
            j["bands"].push_back({{"name", pipeline::band_label(*c, b)}, {"length", length}, {"energy", energy}});
        }
    } else if (const auto* d = std::get_if<double>(&v)) {
        j["value"] = *d;
    } else if (const auto* r = std::get_if<Report>(&v)) {
        for (const auto& [name, value] : r->fields)
            std::visit([&, &key = name](const auto& x) { j["fields"][key] = x; }, value);
    }
    return j;
}

core::Result<void> save_probe(const std::filesystem::path& dir, const std::string& name, const pipeline::Value& v, std::string_view format) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (format == "npy") {
        if (const auto* a = std::get_if<core::AudioBuffer>(&v)) {
            const auto entries = io::signal_entries(*a);
            return io::write_npy(dir / pipeline::utf8_path(name + ".npy"), entries.front().second);
        }
        const auto entries = pipeline::value_entries(v);
        if (!entries) return std::unexpected{entries.error()};
        return io::write_npz(dir / pipeline::utf8_path(name + ".npz"), *entries);
    }
    if (const auto* a = std::get_if<core::AudioBuffer>(&v); a && format == "json") {
        nlohmann::json j{{"rate", a->sample_rate}, {"channels", a->channels}};
        const auto path = dir / pipeline::utf8_path(name + ".json");
        std::ofstream out{path};
        out << j.dump(2) << '\n';
        if (!out) return core::make_error(core::Errc::io_error, "cannot write " + path.string());
        return {};
    }
    if (const auto* a = std::get_if<core::AudioBuffer>(&v)) {
        auto copy = *a;
        copy.sample_rate = std::max(1.0, std::round(copy.sample_rate));
        io::WavWriteOptions o;
        o.format = io::SampleFormat::float32;
        o.dither = false;
        auto written = io::write_wav(dir / (name + ".wav"), copy, o);
        if (!written) return std::unexpected{written.error()};
        return {};
    }
    nlohmann::json j = summary(v);
    if (const auto* c = std::get_if<pipeline::Coeffs>(&v)) {
        j["channels"] = nlohmann::json::array();
        for (const auto& ch : c->channels) j["channels"].push_back(ch.bands);
    }
    std::ofstream out{dir / (name + ".json")};
    out << j.dump(2) << '\n';
    if (!out) return core::make_error(core::Errc::io_error, "cannot write " + (dir / (name + ".json")).string());
    return {};
}

std::string size_text(std::size_t bytes) {
    if (bytes == 0) return "—";
    if (bytes < 1024) return fmt::format("{} B", bytes);
    if (bytes < 1024 * 1024) return fmt::format("{:.1f} KB", static_cast<double>(bytes) / 1024.0);
    return fmt::format("{:.1f} MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
}

std::string state_mark(pipeline::NodeState s) {
    switch (s) {
    case pipeline::NodeState::done: return "✓";
    case pipeline::NodeState::cached: return "=";
    case pipeline::NodeState::failed: return "✗";
    case pipeline::NodeState::bypassed: return "–";
    default: return "·";
    }
}

class RunCommand final : public Command {
public:
    explicit RunCommand(CLI::App& app) : sub_{app.add_subcommand("run", tr("cli.run.description"))} {
        sub_->add_option("file", file_, tr("cli.run.file"))->required();
        sub_->add_option("--set", sets_, tr("cli.run.set"));
        sub_->add_option("-o,--output", output_, tr("cli.run.output"));
        sub_->add_option("--probe-dir", probe_dir_, tr("cli.run.probe_dir"));
        sub_->add_option("--report", report_, tr("cli.run.report"));
        sub_->add_option("--values", values_, tr("cli.run.values"));
        sub_->add_option("--probe-format", probe_format_, tr("cli.run.probe_format"))->check(CLI::IsMember({"wav", "json", "npy"}));
        sub_->add_option("--npz", npz_, tr("cli.run.npz"));
        sub_->add_flag("--watch", watch_, tr("cli.run.watch"));
        sub_->add_flag("--json", json_, tr("cli.json.description"));
    }
    bool parsed() const override { return sub_->parsed(); }

    int run(std::ostream& out, std::ostream& err) override {
        if (!watch_) return run_once(out, err);
        const std::filesystem::path file{file_};
        restart_watching();
        const auto previous = std::signal(SIGINT, stop_on_interrupt);
        const auto code = watch_loop(
            [&] {
                const int c = run_once(out, err);
                std::string names;
                for (const auto& f : watched_files(file)) names += (names.empty() ? "" : ", ") + f.filename().string();
                out << std::flush;
                err << fmt::format(fmt::runtime(tr("pipeline.cli.watching")), fmt::arg("files", names)) << std::endl;
                return c;
            },
            [&] { return watched_files(file); }, [] { return !watching_stopped(); }, [] { std::this_thread::sleep_for(std::chrono::milliseconds{300}); });
        std::signal(SIGINT, previous);
        return watching_stopped() ? 0 : code;
    }

private:
    int migrated_from_ = pipeline::kSigVersion;
    std::vector<std::string> migration_notes_, warnings_;

    int json_error(std::ostream& out, const std::filesystem::path& file, int line, const std::string& message) const {
        const auto u = std::filesystem::absolute(file).u8string();
        out << nlohmann::json{{"error", {{"file", std::string{u.begin(), u.end()}}, {"line", line}, {"message", message}}}}.dump() << std::endl;
        return 1;
    }

    int run_once(std::ostream& out, std::ostream& err) {
        const std::filesystem::path file{file_};
        const bool lines = watch_ && json_;
        std::optional<pipeline::PipelineDoc> doc;
        if (watch_) {
            const auto text = read_settled(file);
            if (!text) {
                const auto message = fmt::format(fmt::runtime(tr("pipeline.cli.cannot_read")), fmt::arg("path", file.string()));
                return lines ? json_error(out, file, 0, message) : (report_error(err, {core::Errc::io_error, message}), 1);
            }
            if (nothing_written(*text)) {
                err << tr("cli.watch.partial") << std::endl;
                return 0;
            }
            auto parsed = pipeline::load_sig(*text, {std::filesystem::absolute(file).parent_path()});
            if (!parsed) return lines ? json_error(out, file, parsed.error().line, parsed.error().message) : sig_error(err, file, parsed.error());
            note_migration(err, file, *parsed);
            migrated_from_ = parsed->from_version;
            migration_notes_ = std::move(parsed->notes);
            warnings_ = std::move(parsed->warnings);
            doc = std::move(parsed->doc);
        } else {
            auto loaded = load(file, err);
            if (!loaded) return 1;
            migrated_from_ = loaded->from_version;
            migration_notes_ = std::move(loaded->notes);
            warnings_ = std::move(loaded->warnings);
            doc = std::move(loaded->doc);
        }
        for (const auto& s : sets_)
            if (auto ok = pipeline::apply_set(*doc, s); !ok) return lines ? json_error(out, file, 0, ok.error().message) : (report_error(err, ok.error()), 1);
        if (!output_.empty()) {
            const auto target = std::find_if(doc->nodes.begin(), doc->nodes.end(), [](const auto& n) { return n.type == "wav_out"; });
            if (target == doc->nodes.end()) return lines ? json_error(out, file, 0, tr("pipeline.cli.no_output")) : (report_error(err, {core::Errc::invalid_argument, tr("pipeline.cli.no_output")}), 1);
            target->params["path"] = std::filesystem::absolute(output_).string();
        }
        auto graph = pipeline::build_graph(*doc, std::filesystem::absolute(file).parent_path());
        if (!graph) return lines ? json_error(out, file, graph.error().line, graph.error().message) : sig_error(err, file, graph.error());
        for (const auto& n : graph->nodes)
            if (n.type->id == "listen") err << fmt::format(fmt::runtime(tr("pipeline.cli.listen_skipped")), fmt::arg("node", n.id)) << '\n';

        pipeline::ResultCache cache{0};
        core::CancelToken cancel;
        g_cancel.store(&cancel);
        const auto previous = watch_ ? SIG_ERR : std::signal(SIGINT, cancel_on_interrupt);
        const auto result = pipeline::run_graph(*graph, cache, {}, cancel);
        if (!watch_) std::signal(SIGINT, previous);
        g_cancel.store(nullptr);
        if (!result) {
            if (result.error().code == core::Errc::cancelled) {
                err << tr("pipeline.cli.cancelled") << '\n';
                return 130;
            }
            return lines ? json_error(out, file, 0, result.error().message) : (report_error(err, result.error()), 1);
        }
        std::vector<std::string> probe_names;
        for (const auto& p : graph->probes) probe_names.push_back(p.name);
        for (const auto& [name, value] : result->probes) probe_names.push_back(name);
        const auto files = pipeline::probe_file_names(probe_names);
        if (!probe_dir_.empty())
            for (const auto& [name, value] : result->probes)
                if (auto ok = save_probe(probe_dir_, files.at(name), value, probe_format_); !ok) return report_error(err, ok.error()), 1;
        if (!npz_.empty()) {
            io::NpzEntries all;
            for (const auto& [name, value] : result->probes) {
                auto entries = pipeline::value_entries(value);
                if (!entries) return report_error(err, entries.error()), 1;
                for (auto& e : pipeline::prefixed(files.at(name), std::move(*entries))) all.push_back(std::move(e));
            }
            if (auto ok = io::write_npz(pipeline::utf8_path(npz_), all); !ok) return report_error(err, ok.error()), 1;
        }
        if (!report_.empty())
            if (auto ok = write_run_report(report_, *doc, *graph, *result, file); !ok) return report_error(err, ok.error()), 1;
        if (json_) print_json(*doc, *graph, *result, out, values_, lines, migrated_from_, migration_notes_, warnings_);
        else print_text(*doc, *graph, *result, out, values_);
        return result->checks_passed ? 0 : 3;
    }

    static void print_json(const pipeline::PipelineDoc& doc, const pipeline::Graph& g, const pipeline::RunResult& r, std::ostream& out, std::optional<std::size_t> listed,
                           bool one_line, int migrated_from, const std::vector<std::string>& notes, const std::vector<std::string>& warnings) {
        nlohmann::json j{{"pipeline", doc.name}, {"checks_passed", r.checks_passed}};
        if (migrated_from < pipeline::kSigVersion) {
            j["migrated_from"] = migrated_from;
            j["migration_notes"] = notes;
        }
        if (!warnings.empty()) j["warnings"] = warnings;
        j["nodes"] = nlohmann::json::array();
        for (std::size_t i = 0; i < r.nodes.size(); ++i) {
            const auto& s = r.nodes[i];
            j["nodes"].push_back({{"id", s.id},
                                  {"type", g.nodes[i].type->id},
                                  {"state", std::string{pipeline::to_string(s.state)}},
                                  {"wall_ms", s.wall_seconds * 1e3},
                                  {"cpu_ms", s.cpu_seconds * 1e3},
                                  {"bytes", s.bytes},
                                  {"shape", shape_json(s.shapes)},
                                  {"message", s.message}});
            if (!g.nodes[i].instance.empty()) j["nodes"].back()["instance"] = g.nodes[i].instance;
        }
        j["probes"] = nlohmann::json::object();
        for (const auto& [name, value] : r.probes) j["probes"][name] = summary(value, listed);
        j["reports"] = nlohmann::json::array();
        for (const auto& nr : r.reports) {
            nlohmann::json fields = nlohmann::json::object();
            for (const auto& [name, value] : nr.report.fields)
                std::visit([&, &key = name](const auto& x) { fields[key] = x; }, value);
            j["reports"].push_back({{"node", nr.node}, {"passed", nr.report.passed}, {"fields", fields}});
        }
        if (one_line) out << j.dump() << std::endl;
        else out << j.dump(2) << '\n';
    }

    static void print_text(const pipeline::PipelineDoc& doc, const pipeline::Graph& g, const pipeline::RunResult& r, std::ostream& out, std::optional<std::size_t> listed) {
        out << fmt::format(fmt::runtime(tr("pipeline.cli.header")), fmt::arg("name", doc.name.empty() ? std::string{"—"} : doc.name),
                           fmt::arg("nodes", g.nodes.size()))
            << '\n';
        const auto call_of = [&](std::size_t i) {
            const auto& instance = g.nodes[i].instance;
            return instance.substr(0, instance.find('/'));
        };
        const auto inner_id = [&](std::size_t i) { return "  " + g.nodes[i].id.substr(call_of(i).size() + 1); };
        const auto block_of = [&](std::string_view call) {
            const auto it = std::ranges::find(doc.nodes, call, &pipeline::NodeDecl::id);
            return it == doc.nodes.end() ? std::string{} : it->type;
        };
        std::map<std::string, std::vector<std::size_t>, std::less<>> calls;
        for (const auto i : g.order)
            if (!g.nodes[i].instance.empty()) calls[call_of(i)].push_back(i);
        std::size_t id_width = 0, type_width = 0, shape_width = 0;
        for (std::size_t i = 0; i < g.nodes.size(); ++i) {
            id_width = std::max(id_width, g.nodes[i].instance.empty() ? g.nodes[i].id.size() : inner_id(i).size());
            type_width = std::max(type_width, g.nodes[i].type->id.size());
        }
        for (const auto& [call, members] : calls) {
            id_width = std::max(id_width, call.size());
            type_width = std::max(type_width, block_of(call).size());
        }
        for (const auto& s : r.nodes) shape_width = std::max(shape_width, columns(shape_text(s.shapes)));
        const auto row = [&](const std::string& mark, const std::string& id, const std::string& type, const std::string& shape, double ms, std::size_t bytes) {
            out << fmt::format("  {} {:<{}}  {:<{}}  {}{}  {:>9.1f} ms  {:>10}", mark, id, id_width, type, type_width, shape, std::string(shape_width - columns(shape), ' '), ms,
                               size_text(bytes))
                << '\n';
        };
        const auto node_row = [&](std::size_t i, const std::string& id) {
            const auto& s = r.nodes[i];
            row(state_mark(s.state), id, g.nodes[i].type->id, shape_text(s.shapes), s.wall_seconds * 1e3, s.bytes);
        };
        std::set<std::string, std::less<>> shown;
        for (const auto i : g.order) {
            if (g.nodes[i].instance.empty()) {
                node_row(i, g.nodes[i].id);
                continue;
            }
            const auto call = call_of(i);
            if (!shown.insert(call).second) continue;
            const auto& members = calls.at(call);
            double ms = 0;
            std::size_t bytes = 0;
            const auto all = [&](pipeline::NodeState state) { return std::ranges::all_of(members, [&](std::size_t m) { return r.nodes[m].state == state; }); };
            for (const auto m : members) ms += r.nodes[m].wall_seconds * 1e3, bytes += r.nodes[m].bytes;
            auto state = pipeline::NodeState::done;
            if (std::ranges::any_of(members, [&](std::size_t m) { return r.nodes[m].state == pipeline::NodeState::failed; })) state = pipeline::NodeState::failed;
            else if (all(pipeline::NodeState::cached)) state = pipeline::NodeState::cached;
            else if (all(pipeline::NodeState::bypassed)) state = pipeline::NodeState::bypassed;
            row(state_mark(state), call, block_of(call), "", ms, bytes);
            for (const auto m : members) node_row(m, inner_id(m));
        }
        for (const auto i : g.order) {
            const auto& s = r.nodes[i];
            if (s.state == pipeline::NodeState::failed || s.message.empty()) continue;
            for (std::size_t at = 0; at <= s.message.size();) {
                const auto end = std::min(s.message.find('\n', at), s.message.size());
                out << fmt::format(fmt::runtime(tr("pipeline.cli.note")), fmt::arg("node", s.id), fmt::arg("message", s.message.substr(at, end - at))) << '\n';
                at = end + 1;
            }
        }
        if (!r.probes.empty()) out << tr("pipeline.cli.probes") << '\n';
        for (const auto& [name, value] : r.probes) {
            const auto j = summary(value, listed);
            std::string line = "  " + name + ": " + j["kind"].get<std::string>();
            if (j.contains("length")) line += fmt::format(" · {} × {}", j["channels"].get<std::size_t>(), j["length"].get<std::size_t>());
            if (j.contains("energy")) line += fmt::format(" · energy {:.6g} · peak {:.6g}", j["energy"].get<double>(), j["peak"].get<double>());
            out << line << '\n';
            if (j.contains("values"))
                for (std::size_t c = 0; c < j["values"].size(); ++c) {
                    std::string values = fmt::format("    ch{}:", c);
                    for (const auto& x : j["values"][c]) values += fmt::format(" {:.6g}", x.get<double>());
                    if (j.value("values_cut", false)) values += " …";
                    out << values << '\n';
                }
        }
        if (!r.reports.empty()) out << tr("pipeline.cli.reports") << '\n';
        for (const auto& nr : r.reports) {
            std::string fields;
            for (const auto& [name, value] : nr.report.fields)
                fields += (fields.empty() ? "" : " · ") + name + " = " +
                          std::visit([](const auto& x) {
                              if constexpr (std::is_same_v<std::decay_t<decltype(x)>, double>) return fmt::format("{:.6g}", x);
                              else return std::string{x};
                          },
                                     value);
            out << "  " << nr.node << ": " << fields << (nr.report.passed ? "" : " — " + tr("pipeline.cli.failed")) << '\n';
        }
    }

    CLI::App* sub_;
    std::string file_, output_, probe_dir_, report_, npz_, probe_format_ = "wav";
    std::vector<std::string> sets_;
    std::optional<std::size_t> values_;
    bool json_ = false, watch_ = false;
};

std::string python_of(const pipeline::BlockType& t) { return python::python_preview(t, {}); }

class ExplainCommand final : public Command {
public:
    explicit ExplainCommand(CLI::App& app) : sub_{app.add_subcommand("explain", tr("cli.explain.description"))} {
        sub_->add_option("block", block_, tr("cli.explain.block"))->required();
        sub_->add_flag("--json", json_, tr("cli.explain.json"));
        sub_->add_option("--graph", graph_, tr("cli.explain.graph"));
    }
    bool parsed() const override { return sub_->parsed(); }

    int run(std::ostream& out, std::ostream& err) override {
        std::vector<std::string> own_names;
        if (!graph_.empty()) {
            const std::filesystem::path file{graph_};
            auto loaded = load(file, err);
            if (!loaded) return 1;
            if (const auto* def = pipeline::find_own_block(loaded->doc, block_)) return explain_own(*def, loaded->doc, file, out);
            for (const auto* list : {&loaded->doc.blocks, &loaded->doc.imported})
                for (const auto& b : *list) own_names.push_back(b.name);
        }
        const auto* type = pipeline::find_block_type(block_);
        if (!type)
            if (const auto found = pipeline::find_user_block(block_, io::process_env())) return explain_own(*pipeline::find_own_block(found->doc, block_), found->doc, found->file, out);
        if (!type) {
            std::vector<std::string> names = own_names;
            for (const auto& b : pipeline::block_types()) names.push_back(b.id);
            const auto closest = pipeline::nearest_name(block_, names);
            return report_error(err, {core::Errc::invalid_argument, fmt::format(fmt::runtime(tr(closest ? "cli.explain.unknown_near" : "cli.explain.unknown")),
                                                                                fmt::arg("block", block_), fmt::arg("near", closest.value_or("")))});
        }
        const auto target = theory::block_theory(type->id);
        std::string where;
        if (target.section) {
            if (const auto* s = theory::find_section(target.id)) where = s->number + " " + s->title;
        } else if (const auto* card = theory::find_card(target.id)) {
            where = card->title;
        }
        if (json_) {
            auto all = nlohmann::json::parse(pipeline::blocks_json(python_of));
            auto it = std::find_if(all.begin(), all.end(), [&](const auto& b) { return b.at("id") == type->id; });
            auto j = *it;
            j["theory"] = where.empty() ? nlohmann::json{} : nlohmann::json{{"kind", target.section ? "section" : "card"}, {"id", target.id}, {"title", where}};
            out << j.dump(1) << '\n';
            return 0;
        }
        out << type->id << " — " << tr_opt("pipeline.block." + type->id).value_or(type->id) << '\n';
        if (const auto about = tr_opt("pipeline.about." + type->id)) out << *about << '\n';
        const auto ports = [](const std::vector<pipeline::PortSpec>& list) {
            std::string text;
            for (const auto& p : list)
                text += (text.empty() ? "" : ", ") + p.name + " (" + std::string{pipeline::to_string(p.type)} + (p.optional ? ", " + tr("docs.blocks.optional") : "") + ")";
            return text.empty() ? std::string{"—"} : text;
        };
        out << '\n' << tr("cli.explain.inputs") << ' ' << ports(type->inputs) << '\n' << tr("cli.explain.outputs") << ' ' << ports(type->outputs) << '\n';
        if (const auto fields = pipeline::report_fields(type->id); !fields.empty()) {
            std::string list;
            for (const auto f : fields) list += (list.empty() ? "" : ", ") + std::string{f};
            out << tr("cli.explain.fields") << ' ' << list << '\n';
        }
        if (!type->params.empty()) out << tr("cli.explain.params") << '\n';
        for (const auto& p : type->params) {
            std::string head = "  " + p.name + " = " + (p.fallback.empty() ? std::string{"—"} : p.fallback);
            if (!p.choices.empty()) {
                std::string list;
                for (const auto& c : p.choices) list += (list.empty() ? "" : ", ") + c;
                head += " (" + list + ")";
            } else if (std::isfinite(p.min) && std::isfinite(p.max)) {
                head += fmt::format(" ({:g}…{:g})", p.min, p.max);
            }
            out << head << '\n';
            if (const auto note = tr_opt("pipeline.param." + type->id + "." + p.name)) out << "      " << *note << '\n';
            for (const auto& c : p.choices)
                if (const auto note = tr_opt("pipeline.param." + type->id + "." + p.name + "." + c)) out << "      " << c << " — " << *note << '\n';
        }
        if (const auto code = python_of(*type); !code.empty()) {
            out << '\n' << tr("cli.explain.python") << '\n';
            for (std::size_t at = 0; at < code.size();) {
                const auto end = std::min(code.find('\n', at), code.size());
                out << "    " << code.substr(at, end - at) << '\n';
                at = end + 1;
            }
        }
        if (!where.empty()) out << '\n' << fmt::format(fmt::runtime(tr(target.section ? "cli.explain.section" : "cli.explain.card")), fmt::arg("title", where)) << '\n';
        return 0;
    }

private:
    CLI::App* sub_;
    int explain_own(const pipeline::BlockDef& def, const pipeline::PipelineDoc& doc, const std::filesystem::path& file, std::ostream& out) const {
        const auto types = pipeline::own_block_types(doc);
        const auto type = std::ranges::find(types, def.name, &pipeline::BlockType::id);
        const auto origin = def.origin.empty() ? file : def.origin;
        std::string about;
        for (const auto& line : def.comments.above) {
            auto text = std::string_view{line};
            if (text.starts_with('#')) text.remove_prefix(1);
            if (text.starts_with(' ')) text.remove_prefix(1);
            about += (about.empty() ? "" : "\n") + std::string{text};
        }
        const auto ports_json = [](const std::vector<pipeline::PortSpec>& list) {
            auto j = nlohmann::json::array();
            for (const auto& p : list) j.push_back({{"name", p.name}, {"type", std::string{pipeline::to_string(p.type)}}, {"optional", p.optional}});
            return j;
        };
        if (json_) {
            nlohmann::json j{{"id", def.name},       {"own", true},
                             {"file", origin.string()}, {"line", def.line},
                             {"description", about}, {"inputs", ports_json(type->inputs)},
                             {"outputs", ports_json(type->outputs)}, {"params", nlohmann::json::array()},
                             {"definition", pipeline::block_text(def, doc)}};
            for (const auto& key : def.order) j["params"].push_back({{"name", key}, {"default", def.defaults.at(key)}});
            out << j.dump(1) << '\n';
            return 0;
        }
        out << fmt::format(fmt::runtime(tr("cli.explain.own")), fmt::arg("name", def.name), fmt::arg("file", origin.filename().string()), fmt::arg("line", def.line)) << '\n';
        for (const auto& section : theory::user_block_card(def, doc).sections) {
            out << '\n' << section.heading << '\n';
            auto body = std::string_view{section.body};
            const bool code = body.starts_with("```");
            if (code) body = body.substr(body.find('\n') + 1, body.rfind("```") - body.find('\n') - 1);
            for (std::size_t at = 0; at < body.size();) {
                const auto stop = std::min(body.find('\n', at), body.size());
                const auto line = body.substr(at, stop - at);
                out << (code && !line.empty() ? "    " : "") << line << '\n';
                at = stop + 1;
            }
        }
        return 0;
    }

    std::string block_, graph_;
    bool json_ = false;
};

class SweepCommand final : public Command {
public:
    explicit SweepCommand(CLI::App& app) : sub_{app.add_subcommand("sweep", tr("cli.sweep.description"))} {
        sub_->add_option("file", file_, tr("cli.run.file"))->required();
        sub_->add_option("--vary", vary_, tr("cli.sweep.vary"))->required();
        sub_->add_option("--measure", measures_, tr("cli.sweep.measure"))->required();
        sub_->add_option("--set", sets_, tr("cli.run.set"));
        sub_->add_option("--csv", csv_, tr("cli.sweep.csv"));
        sub_->add_option("--svg", svg_, tr("cli.sweep.svg"));
        sub_->add_flag("--json", json_, tr("cli.json.description"));
    }
    bool parsed() const override { return sub_->parsed(); }

    int run(std::ostream& out, std::ostream& err) override {
        const std::filesystem::path file{file_};
        auto loaded = load(file, err);
        if (!loaded) return 1;
        auto doc = std::optional<pipeline::PipelineDoc>{std::move(loaded->doc)};
        for (const auto& s : sets_)
            if (auto ok = pipeline::apply_set(*doc, s); !ok) return report_error(err, ok.error()), 1;
        auto axis = pipeline::parse_vary(vary_);
        if (!axis) return report_error(err, axis.error()), 1;
        std::vector<pipeline::Measure> measures;
        for (const auto& text : measures_) {
            auto m = pipeline::parse_measure(text);
            if (!m) return report_error(err, m.error()), 1;
            measures.push_back(std::move(*m));
        }
        core::CancelToken cancel;
        g_cancel.store(&cancel);
        const auto previous = std::signal(SIGINT, cancel_on_interrupt);
        const auto result = pipeline::run_sweep(*doc, std::filesystem::absolute(file).parent_path(), std::move(*axis), std::move(measures), cancel);
        std::signal(SIGINT, previous);
        g_cancel.store(nullptr);
        if (!result) return report_error(err, result.error()), result.error().code == core::Errc::cancelled ? 130 : 1;
        const auto param = pipeline::axis_name(result->axis);
        if (!csv_.empty())
            if (auto ok = io::write_file_atomic(csv_, sweep_csv(*result)); !ok) return report_error(err, ok.error()), 1;
        if (!svg_.empty())
            if (auto ok = io::write_file_atomic(svg_, svg::to_svg(sweep_chart(*result))); !ok) return report_error(err, ok.error()), 1;
        if (json_) {
            nlohmann::json j{{"param", param}, {"measures", nlohmann::json::array()}, {"rows", nlohmann::json::array()}};
            for (const auto& m : result->measures) j["measures"].push_back(m.text);
            for (const auto& row : result->rows) {
                auto values = nlohmann::json::array();
                for (const auto& v : row.results) values.push_back(v ? nlohmann::json(*v) : nlohmann::json(nullptr));
                j["rows"].push_back({{"value", row.value}, {"results", values}, {"error", row.error}});
            }
            out << j.dump(2) << '\n';
            return 0;
        }
        out << fmt::format(fmt::runtime(tr("pipeline.cli.sweep_header")), fmt::arg("param", param), fmt::arg("count", result->rows.size())) << '\n';
        std::vector<std::string> header{param};
        for (const auto& m : result->measures) header.push_back(m.text);
        std::vector<std::vector<std::string>> cells;
        for (const auto& row : result->rows) {
            std::vector<std::string> line{row.value};
            if (!row.error.empty()) line.push_back(tr("pipeline.cli.sweep_error") + ": " + row.error);
            else
                for (const auto& v : row.results) line.push_back(v ? fmt::format("{:.6g}", *v) : std::string{"—"});
            cells.push_back(std::move(line));
        }
        std::vector<std::size_t> widths(header.size(), 0);
        for (std::size_t c = 0; c < header.size(); ++c) widths[c] = columns(header[c]);
        for (const auto& line : cells)
            for (std::size_t c = 0; c < line.size() && c < widths.size(); ++c)
                if (c + 1 < line.size() || line.size() == widths.size()) widths[c] = std::max(widths[c], columns(line[c]));
        const auto print = [&](const std::vector<std::string>& line) {
            std::string text = " ";
            for (std::size_t c = 0; c < line.size(); ++c)
                text += " " + line[c] + (c + 1 < line.size() && c < widths.size() ? std::string(widths[c] - std::min(widths[c], columns(line[c])) + 1, ' ') : std::string{});
            out << text << '\n';
        };
        print(header);
        for (const auto& line : cells) print(line);
        return 0;
    }

private:
    static std::string sweep_csv(const pipeline::SweepResult& r) {
        std::string out = pipeline::axis_name(r.axis);
        for (const auto& m : r.measures) out += "," + m.text;
        out += "\n";
        for (const auto& row : r.rows) {
            out += row.value;
            for (const auto& v : row.results) out += "," + (v ? fmt::format("{}", *v) : std::string{});
            out += "\n";
        }
        return out;
    }

    static svg::Chart sweep_chart(const pipeline::SweepResult& r) {
        svg::Chart c;
        c.title = pipeline::axis_name(r.axis);
        std::vector<double> xs;
        bool numeric_axis = true;
        for (std::size_t k = 0; k < r.rows.size(); ++k) {
            const auto v = pipeline::numeric(r.rows[k].value);
            numeric_axis = numeric_axis && v.has_value();
            xs.push_back(v.value_or(static_cast<double>(k)));
        }
        if (!numeric_axis)
            for (std::size_t k = 0; k < xs.size(); ++k) xs[k] = static_cast<double>(k);
        const auto [lo, hi] = xs.empty() ? std::pair{0.0, 1.0} : std::pair{*std::min_element(xs.begin(), xs.end()), *std::max_element(xs.begin(), xs.end())};
        c.x = {lo, hi > lo ? hi : lo + 1, svg::Scale::linear, c.title};
        double ylo = 1e300, yhi = -1e300;
        static constexpr std::array<const char*, 6> kColours{"#0072B2", "#D55E00", "#009E73", "#E69F00", "#56B4E9", "#CC79A7"};
        for (std::size_t j = 0; j < r.measures.size(); ++j) {
            svg::Series s{r.measures[j].text, kColours[j % kColours.size()]};
            for (std::size_t k = 0; k < r.rows.size(); ++k) {
                s.x.push_back(xs[k]);
                const auto v = r.rows[k].results.size() > j ? r.rows[k].results[j] : std::nullopt;
                s.y.push_back(v.value_or(NAN));
                if (v) {
                    ylo = std::min(ylo, *v);
                    yhi = std::max(yhi, *v);
                }
            }
            c.series.push_back(std::move(s));
        }
        if (ylo > yhi) ylo = 0, yhi = 1;
        const double pad = yhi > ylo ? 0.05 * (yhi - ylo) : std::max(1.0, std::abs(yhi)) * 0.05;
        c.y = {ylo - pad, yhi + pad};
        return c;
    }

    CLI::App* sub_;
    std::string file_, vary_, csv_, svg_;
    std::vector<std::string> measures_, sets_;
    bool json_ = false;
};

class GraphCommand final : public Command {
public:
    explicit GraphCommand(CLI::App& app) : sub_{app.add_subcommand("graph", tr("cli.graph.description"))} {
        sub_->add_option("file", file_, tr("cli.run.file"))->required();
        sub_->add_flag("--ascii", ascii_, tr("cli.graph.ascii"));
        sub_->add_flag("--expand", expand_, tr("cli.graph.expand"));
    }
    bool parsed() const override { return sub_->parsed(); }

    int run(std::ostream& out, std::ostream& err) override {
        const std::filesystem::path file{file_};
        auto loaded = load(file, err);
        if (!loaded) return 1;
        auto doc = std::optional<pipeline::PipelineDoc>{std::move(loaded->doc)};
        auto graph = pipeline::build_graph(*doc, std::filesystem::absolute(file).parent_path(), {.collapse = !expand_});
        if (!graph) return sig_error(err, file, graph.error());
        for (const auto& line : pipeline::draw_graph(*graph, ascii_)) out << line << '\n';
        return 0;
    }

private:
    CLI::App* sub_;
    std::string file_;
    bool ascii_ = false, expand_ = false;
};

class BlocksCommand final : public Command {
public:
    explicit BlocksCommand(CLI::App& app) : sub_{app.add_subcommand("blocks", tr("cli.blocks.description"))} {
        sub_->add_flag("--markdown", markdown_, tr("cli.blocks.markdown"));
        sub_->add_flag("--json", json_, tr("cli.blocks.json"));
    }
    bool parsed() const override { return sub_->parsed(); }

    int run(std::ostream& out, std::ostream&) override {
        out << (json_ ? pipeline::blocks_json(python_of) : markdown_ ? pipeline::blocks_markdown() : pipeline::blocks_text());
        return 0;
    }

private:
    CLI::App* sub_;
    bool markdown_ = false, json_ = false;
};

}  // namespace

class PythonCommand final : public Command {
public:
    explicit PythonCommand(CLI::App& app) : sub_{app.add_subcommand("python", tr("cli.python.description"))} {
        sub_->add_option("file", file_, tr("cli.run.file"))->required();
        sub_->add_option("-o,--output", output_, tr("cli.python.output"));
        sub_->add_option("--set", sets_, tr("cli.run.set"));
    }
    bool parsed() const override { return sub_->parsed(); }

    int run(std::ostream& out, std::ostream& err) override {
        const std::filesystem::path file{file_};
        auto loaded = load(file, err);
        if (!loaded) return 1;
        auto doc = std::optional<pipeline::PipelineDoc>{std::move(loaded->doc)};
        for (const auto& s : sets_)
            if (auto ok = pipeline::apply_set(*doc, s); !ok) return report_error(err, ok.error()), 1;
        auto target = output_.empty() ? std::filesystem::path{file}.replace_extension(".py") : pipeline::utf8_path(output_);
        if (auto ok = python::check_script_name(target); !ok) return report_error(err, ok.error()), err << tr("python.module_name_cli") << '\n', 2;
        if (std::error_code ec; std::filesystem::equivalent(target, file, ec))
            return report_error(err, {core::Errc::invalid_argument, tr("python.same_file")}), 2;
        const auto base = std::filesystem::absolute(file).parent_path();
        auto graph = pipeline::build_graph(*doc, base);
        if (!graph) return sig_error(err, file, graph.error());
        std::string source;
        if (loaded->from_version < pipeline::kSigVersion) {
            source = pipeline::write_sig(*doc);
            auto again = pipeline::load_sig(source, {base});
            if (!again) return sig_error(err, file, again.error());
            doc = std::move(again->doc);
            graph = pipeline::build_graph(*doc, base);
            if (!graph) return sig_error(err, file, graph.error());
        } else {
            std::ifstream in{file, std::ios::binary};
            source.assign(std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{});
        }
        core::CancelToken cancel;
        const bool notebook = target.extension() == ".ipynb";
        const python::ScriptOptions options{notebook ? python::ScriptKind::notebook : python::ScriptKind::script, target, file, source};
        const auto script = python::build_script(*doc, *graph, options, cancel);
        if (!script) return report_error(err, script.error()), 1;
        auto data = target;
        data.replace_extension(".npz");
        if (auto ok = io::write_file_atomic(target, script->text); !ok) return report_error(err, ok.error()), 1;
        if (auto ok = io::write_npz(data, script->data); !ok) return report_error(err, ok.error()), 1;
        const auto name = [](const std::filesystem::path& p) {
            const auto u = p.filename().u8string();
            return std::string{u.begin(), u.end()};
        };
        out << fmt::format(fmt::runtime(tr(notebook ? "python.written_notebook" : "python.written")), fmt::arg("script", name(target)), fmt::arg("data", name(data))) << '\n';
        return 0;
    }

private:
    CLI::App* sub_;
    std::string file_, output_;
    std::vector<std::string> sets_;
};

void add_pipeline_commands(CLI::App& app, Commands& commands) {
    commands.push_back(std::make_unique<PythonCommand>(app));
    commands.push_back(std::make_unique<RunCommand>(app));
    commands.push_back(std::make_unique<GraphCommand>(app));
    commands.push_back(std::make_unique<SweepCommand>(app));
    commands.push_back(std::make_unique<BlocksCommand>(app));
    commands.push_back(std::make_unique<ExplainCommand>(app));
}

}  // namespace signals::cli
