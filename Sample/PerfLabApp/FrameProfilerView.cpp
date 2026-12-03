#include "FrameProfilerView.h"
#include "ApplicationCore.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include "Application/UI/UIParts.h"
#include "Application/UI/UIButton.h"
#include "Application/UI/UIText.h"
#include "Application/UI/UILayout.h"

namespace SasamiEngine::Sample::PerfLab
{
    using namespace Common::Profiler;

    namespace
    {
        constexpr float kRowHeight = 18.0f;
        constexpr float kLaneGap = 6.0f;
        constexpr float kLabelWidth = 80.0f;

        // Stable per-name colour: golden-ratio hue walk over the interned id.
        ImU32 ZoneColor(uint32_t nameId)
        {
            const float hue = static_cast<float>(nameId) * 0.618034f;
            float r = 0.0f;
            float g = 0.0f;
            float b = 0.0f;
            ImGui::ColorConvertHSVtoRGB(hue - static_cast<float>(static_cast<int>(hue)), 0.55f, 0.85f, r, g, b);
            return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, 1.0f));
        }

        std::string JsonEscape(const std::string& text)
        {
            std::string out;
            out.reserve(text.size());
            for (const char c : text) {
                if (c == '"' || c == '\\') {
                    out += '\\';
                    out += c;
                } else if (static_cast<unsigned char>(c) < 0x20) {
                    char escaped[8] = {};
                    std::snprintf(escaped, sizeof(escaped), "\\u%04x", static_cast<unsigned>(c));
                    out += escaped;
                } else {
                    out += c;
                }
            }
            return out;
        }

        double ZoneMs(const CpuZone& zone)
        {
            return CpuTicksToMs(zone.endTicks - zone.beginTicks);
        }
    }

    const std::string& FrameProfilerView::ZoneName(uint32_t nameId)
    {
        // Ids are never reused, so a cached name stays valid.
        while (m_names.size() <= nameId) {
            m_names.push_back(GetCpuZoneName(static_cast<uint32_t>(m_names.size())));
        }
        return m_names[nameId];
    }

    void FrameProfilerView::SetCapture(bool enabled)
    {
        if (enabled && !IsCpuCaptureEnabled()) {
            ClearCpuFrames();
            m_gpu.clear();
            m_follow = true;
        }
        SetCpuCaptureEnabled(enabled);
    }

    void FrameProfilerView::Tick(ApplicationCore& app)
    {
        if (!IsCpuCaptureEnabled() || !app.IsRendererReady()) {
            return;
        }
        GpuSample sample;
        m_gpuLatencyFrames = app.GetGpuTimingLatencyFrames();
        sample.passes = app.GetGpuPassTimings();
        for (const auto& pass : sample.passes) {
            sample.totalMs += pass.milliseconds;
        }
        m_gpu.push_back(std::move(sample));
        while (m_gpu.size() > kMaxCpuFrames) {
            m_gpu.pop_front();
        }
    }

    void FrameProfilerView::RefreshSnapshot()
    {
        GetCpuFrameHistory(m_history);
        if (m_history.empty()) {
            m_frameValid = false;
            return;
        }
        const bool selectedGone = std::none_of(m_history.begin(), m_history.end(),
            [this](const CpuFrameSummary& s) { return s.frameIndex == m_selectedFrame; });
        if (m_follow || selectedGone) {
            m_selectedFrame = m_history.back().frameIndex;
        }
        if (!m_frameValid || m_frame.frameIndex != m_selectedFrame || m_follow) {
            m_frameValid = CopyCpuFrame(m_selectedFrame, m_frame);
        }
    }

    void FrameProfilerView::Draw(const std::filesystem::path& dumpDir)
    {
        bool capture = IsCpuCaptureEnabled();
        if (UI::Checkbox("Capture", &capture)) {
            SetCapture(capture);
        }
        ImGui::SameLine();
        UI::Checkbox("Follow latest", &m_follow);
        ImGui::SameLine();
        if (UI::Button("Save trace")) {
            std::string error;
            const std::filesystem::path path = dumpDir / "perf_trace.json";
            m_lastDump = WriteChromeTrace(path, kMaxCpuFrames, error) ? path.string() : ("error: " + error);
        }
        if (!m_lastDump.empty()) {
            ImGui::SameLine();
            UI::TextDisabled("%s", m_lastDump.c_str());
        }
        UI::TextDisabled("CPU: Profiler::ScopedCpuEvent zones. GPU: newest resolved pass timings (~%u frames late, durations only).",
                            m_gpuLatencyFrames);

        RefreshSnapshot();
        if (m_history.empty()) {
            ImGui::TextUnformatted(capture ? "Waiting for the first frame..." : "Turn Capture on (or perf.profile on).");
            return;
        }
        DrawHistoryGraph();
        UI::Separator();
        DrawTimeline();
        if (ImGui::BeginTabBar("##profilerTables")) {
            if (ImGui::BeginTabItem("CPU zones")) {
                DrawZoneTable();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("GPU passes")) {
                DrawGpuTable();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
    }

    void FrameProfilerView::DrawHistoryGraph()
    {
        double maxMs = 0.0;
        double sumMs = 0.0;
        for (const CpuFrameSummary& s : m_history) {
            maxMs = (std::max)(maxMs, s.milliseconds);
            sumMs += s.milliseconds;
        }
        const double avgMs = sumMs / static_cast<double>(m_history.size());
        double gpuAvg = 0.0;
        for (const GpuSample& g : m_gpu) {
            gpuAvg += g.totalMs;
        }
        gpuAvg = m_gpu.empty() ? 0.0 : gpuAvg / static_cast<double>(m_gpu.size());
        UI::Text("Frames %zu  CPU frame avg %.2f ms (%.1f fps)  max %.2f ms  GPU passes avg %.2f ms",
                    m_history.size(), avgMs, avgMs > 0.0 ? 1000.0 / avgMs : 0.0, maxMs, gpuAvg);

        const float width = (std::max)(ImGui::GetContentRegionAvail().x, 100.0f);
        const float height = 90.0f;
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##frameHistory", ImVec2(width, height));
        const bool hovered = ImGui::IsItemHovered();
        const bool clicked = ImGui::IsItemClicked();
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(origin, ImVec2(origin.x + width, origin.y + height), IM_COL32(20, 22, 26, 255));

        // Scale snaps to 16.7 / 33.3 / 66.7 ms ... so the reference lines stay put while it runs.
        double scaleMs = 1000.0 / 60.0;
        while (scaleMs < maxMs * 1.05 && scaleMs < 4000.0) {
            scaleMs *= 2.0;
        }
        const auto yOf = [&](double ms) {
            return origin.y + height - static_cast<float>((std::min)(ms / scaleMs, 1.0)) * height;
        };
        for (const double line : { 1000.0 / 60.0, 1000.0 / 30.0 }) {
            if (line < scaleMs) {
                const float y = yOf(line);
                draw->AddLine(ImVec2(origin.x, y), ImVec2(origin.x + width, y), IM_COL32(255, 255, 255, 50));
                char label[32] = {};
                std::snprintf(label, sizeof(label), "%.1f ms", line);
                draw->AddText(ImVec2(origin.x + 2.0f, y - 14.0f), IM_COL32(200, 200, 200, 120), label);
            }
        }

        const size_t count = m_history.size();
        const float barWidth = width / static_cast<float>(kMaxCpuFrames);
        // Newest frame at the right edge; GPU samples are aligned from the right too.
        const float startX = origin.x + width - barWidth * static_cast<float>(count);
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        for (size_t i = 0; i < count; ++i) {
            const CpuFrameSummary& s = m_history[i];
            const float x0 = startX + barWidth * static_cast<float>(i);
            const float x1 = x0 + (std::max)(barWidth - 1.0f, 1.0f);
            const bool selected = s.frameIndex == m_selectedFrame;
            ImU32 color = s.milliseconds > 1000.0 / 30.0 ? IM_COL32(230, 90, 70, 255)
                        : s.milliseconds > 1000.0 / 60.0 ? IM_COL32(230, 190, 70, 255)
                                                          : IM_COL32(90, 190, 110, 255);
            if (selected) {
                color = IM_COL32(255, 255, 255, 255);
            }
            draw->AddRectFilled(ImVec2(x0, yOf(s.milliseconds)), ImVec2(x1, origin.y + height), color);
            if (hovered && mouse.x >= x0 && mouse.x < x0 + barWidth) {
                ImGui::SetTooltip("frame %llu\nCPU %.3f ms\nzones %u", static_cast<unsigned long long>(s.frameIndex),
                                  s.milliseconds, s.zoneCount);
                if (clicked) {
                    m_selectedFrame = s.frameIndex;
                    m_follow = false;
                }
            }
        }
        const size_t gpuCount = m_gpu.size();
        const float gpuStartX = origin.x + width - barWidth * static_cast<float>(gpuCount);
        for (size_t i = 1; i < gpuCount; ++i) {
            const float x0 = gpuStartX + barWidth * (static_cast<float>(i) - 0.5f);
            draw->AddLine(ImVec2(x0, yOf(m_gpu[i - 1].totalMs)), ImVec2(x0 + barWidth, yOf(m_gpu[i].totalMs)),
                          IM_COL32(110, 170, 255, 255), 1.5f);
        }
        draw->AddText(ImVec2(origin.x + width - 150.0f, origin.y + 2.0f), IM_COL32(110, 170, 255, 255), "GPU pass total");
    }

    void FrameProfilerView::DrawTimeline()
    {
        if (!m_frameValid) {
            UI::TextDisabled("Selected frame is no longer kept.");
            return;
        }
        const CpuFrameCapture& frame = m_frame;
        const double frameMs = CpuTicksToMs(frame.endTicks - frame.beginTicks);
        UI::Text("Frame %llu  %.3f ms  zones %zu%s", static_cast<unsigned long long>(frame.frameIndex), frameMs,
                    frame.zones.size(), frame.droppedZones ? "  (zones dropped, cap reached)" : "");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(160.0f);
        UI::SliderFloat("Zoom", &m_zoom, 1.0f, 64.0f, "%.1fx", ImGuiSliderFlags_Logarithmic);

        // Lanes: one per thread that has zones in this frame, Main (index 0 in practice) first.
        std::map<uint32_t, uint32_t> maxDepth;
        for (const CpuZone& zone : frame.zones) {
            uint32_t& depth = maxDepth[zone.threadIndex];
            depth = (std::max)(depth, zone.depth);
        }
        float contentHeight = 0.0f;
        for (const auto& [thread, depth] : maxDepth) {
            contentHeight += static_cast<float>(depth + 1) * kRowHeight + kLaneGap;
        }
        const float viewHeight = (std::min)(contentHeight + 20.0f, 320.0f);
        if (!ImGui::BeginChild("##timeline", ImVec2(0.0f, viewHeight), ImGuiChildFlags_Borders,
                               ImGuiWindowFlags_HorizontalScrollbar)) {
            ImGui::EndChild();
            return;
        }
        const float viewWidth = ImGui::GetContentRegionAvail().x;
        const float plotWidth = (std::max)((viewWidth - kLabelWidth) * m_zoom, 50.0f);
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(kLabelWidth + plotWidth, contentHeight));
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const double spanTicks = static_cast<double>((std::max)(frame.endTicks - frame.beginTicks, int64_t(1)));
        const auto xOf = [&](int64_t ticks) {
            const double t = static_cast<double>(ticks - frame.beginTicks) / spanTicks;
            return origin.x + kLabelWidth + static_cast<float>(std::clamp(t, 0.0, 1.0)) * plotWidth;
        };

        // Millisecond ticks across the frame.
        const double stepMs = frameMs > 0.0 ? (std::max)(0.1, std::pow(10.0, std::floor(std::log10(frameMs / m_zoom)))) : 1.0;
        for (double ms = 0.0; ms <= frameMs; ms += stepMs) {
            const float x = origin.x + kLabelWidth + static_cast<float>(ms / frameMs) * plotWidth;
            draw->AddLine(ImVec2(x, origin.y), ImVec2(x, origin.y + contentHeight), IM_COL32(255, 255, 255, 25));
        }

        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const bool windowHovered = ImGui::IsWindowHovered();
        std::map<uint32_t, float> laneTop;
        float y = origin.y;
        for (const auto& [thread, depth] : maxDepth) {
            laneTop[thread] = y;
            y += static_cast<float>(depth + 1) * kRowHeight + kLaneGap;
        }
        for (const CpuZone& zone : frame.zones) {
            const float x0 = xOf(zone.beginTicks);
            const float x1 = (std::max)(xOf(zone.endTicks), x0 + 1.0f);
            const float y0 = laneTop[zone.threadIndex] + static_cast<float>(zone.depth) * kRowHeight;
            const float y1 = y0 + kRowHeight - 1.0f;
            draw->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), ZoneColor(zone.nameId));
            const std::string& name = ZoneName(zone.nameId);
            if (x1 - x0 > 30.0f) {
                draw->PushClipRect(ImVec2(x0, y0), ImVec2(x1, y1), true);
                draw->AddText(ImVec2(x0 + 3.0f, y0 + 2.0f), IM_COL32(0, 0, 0, 255), name.c_str());
                draw->PopClipRect();
            }
            if (windowHovered && mouse.x >= x0 && mouse.x < x1 && mouse.y >= y0 && mouse.y < y1) {
                ImGui::SetTooltip("%s\n%.4f ms\nstart +%.4f ms\ndepth %u", name.c_str(), ZoneMs(zone),
                                  CpuTicksToMs(zone.beginTicks - frame.beginTicks), zone.depth);
            }
        }
        // Thread labels stay at the left edge while scrolling.
        const float labelX = origin.x + ImGui::GetScrollX();
        for (const auto& [thread, top] : laneTop) {
            draw->AddRectFilled(ImVec2(labelX, top), ImVec2(labelX + kLabelWidth - 4.0f, top + kRowHeight),
                                IM_COL32(40, 44, 52, 255));
            draw->AddText(ImVec2(labelX + 3.0f, top + 2.0f), IM_COL32(230, 230, 230, 255),
                          GetCpuThreadName(thread).c_str());
        }
        ImGui::EndChild();
    }

    std::vector<FrameProfilerView::ZoneStat> FrameProfilerView::AggregateZones(const std::vector<CpuFrameCapture>& frames) const
    {
        std::map<uint32_t, ZoneStat> byName;
        for (const CpuFrameCapture& frame : frames) {
            for (const CpuZone& zone : frame.zones) {
                ZoneStat& stat = byName[zone.nameId];
                stat.nameId = zone.nameId;
                ++stat.calls;
                const double ms = ZoneMs(zone);
                stat.totalMs += ms;
                stat.maxMs = (std::max)(stat.maxMs, ms);
            }
        }
        std::vector<ZoneStat> stats;
        for (const auto& [id, stat] : byName) {
            stats.push_back(stat);
        }
        std::sort(stats.begin(), stats.end(), [](const ZoneStat& a, const ZoneStat& b) { return a.totalMs > b.totalMs; });
        return stats;
    }

    std::vector<FrameProfilerView::PassStat> FrameProfilerView::AggregatePasses() const
    {
        std::vector<PassStat> stats;
        if (m_gpu.empty()) {
            return stats;
        }
        std::map<std::string, std::pair<double, double>> sumMax;
        for (const GpuSample& sample : m_gpu) {
            for (const auto& pass : sample.passes) {
                auto& entry = sumMax[pass.name];
                entry.first += pass.milliseconds;
                entry.second = (std::max)(entry.second, pass.milliseconds);
            }
        }
        for (const auto& pass : m_gpu.back().passes) {
            const auto it = sumMax.find(pass.name);
            PassStat stat;
            stat.name = pass.name;
            stat.latestMs = pass.milliseconds;
            stat.avgMs = it->second.first / static_cast<double>(m_gpu.size());
            stat.maxMs = it->second.second;
            stats.push_back(stat);
        }
        return stats;
    }

    void FrameProfilerView::DrawZoneTable()
    {
        if (!m_frameValid) {
            return;
        }
        // Inclusive times of the selected frame; nested zones are counted inside their parents too.
        const std::vector<ZoneStat> stats = AggregateZones({ m_frame });
        const double frameMs = CpuTicksToMs(m_frame.endTicks - m_frame.beginTicks);
        const ImGuiTableFlags flags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit
            | ImGuiTableFlags_ScrollY;
        if (!ImGui::BeginTable("##zones", 5, flags, ImVec2(0.0f, 220.0f))) {
            return;
        }
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Zone");
        ImGui::TableSetupColumn("Calls");
        ImGui::TableSetupColumn("Total ms");
        ImGui::TableSetupColumn("Max ms");
        ImGui::TableSetupColumn("% of frame", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();
        for (const ZoneStat& stat : stats) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::ColorButton("##c", ImGui::ColorConvertU32ToFloat4(ZoneColor(stat.nameId)),
                               ImGuiColorEditFlags_NoTooltip, ImVec2(10.0f, 10.0f));
            ImGui::SameLine();
            ImGui::TextUnformatted(ZoneName(stat.nameId).c_str());
            ImGui::TableNextColumn();
            UI::Text("%u", stat.calls);
            ImGui::TableNextColumn();
            UI::Text("%.3f", stat.totalMs);
            ImGui::TableNextColumn();
            UI::Text("%.3f", stat.maxMs);
            ImGui::TableNextColumn();
            // Worker zones run beside the main thread, so the sum can exceed 100%.
            const float fraction = frameMs > 0.0 ? static_cast<float>(stat.totalMs / frameMs) : 0.0f;
            char label[32] = {};
            std::snprintf(label, sizeof(label), "%.1f%%", fraction * 100.0f);
            ImGui::ProgressBar((std::min)(fraction, 1.0f), ImVec2(-1.0f, 0.0f), label);
        }
        ImGui::EndTable();
    }

    void FrameProfilerView::DrawGpuTable()
    {
        const std::vector<PassStat> stats = AggregatePasses();
        if (stats.empty()) {
            UI::TextDisabled("No GPU timings (DX12 only; empty for the first few frames).");
            return;
        }
        double total = 0.0;
        for (const PassStat& stat : stats) {
            total += stat.latestMs;
        }
        const ImGuiTableFlags flags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit
            | ImGuiTableFlags_ScrollY;
        if (!ImGui::BeginTable("##gpuPasses", 5, flags, ImVec2(0.0f, 220.0f))) {
            return;
        }
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Pass");
        ImGui::TableSetupColumn("Latest ms");
        ImGui::TableSetupColumn("Avg ms");
        ImGui::TableSetupColumn("Max ms");
        ImGui::TableSetupColumn("Share (latest)", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();
        for (const PassStat& stat : stats) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(stat.name.c_str());
            ImGui::TableNextColumn();
            UI::Text("%.3f", stat.latestMs);
            ImGui::TableNextColumn();
            UI::Text("%.3f", stat.avgMs);
            ImGui::TableNextColumn();
            UI::Text("%.3f", stat.maxMs);
            ImGui::TableNextColumn();
            const float fraction = total > 0.0 ? static_cast<float>(stat.latestMs / total) : 0.0f;
            char label[32] = {};
            std::snprintf(label, sizeof(label), "%.1f%%", fraction * 100.0f);
            ImGui::ProgressBar(fraction, ImVec2(-1.0f, 0.0f), label);
        }
        ImGui::EndTable();
        UI::Text("Sum of passes (latest) %.3f ms over %zu samples", total, m_gpu.size());
    }

    bool FrameProfilerView::WriteChromeTrace(const std::filesystem::path& path, uint32_t maxFrames, std::string& error)
    {
        // Chrome trace event format ("X" complete events, microseconds); opens in ui.perfetto.dev
        // or chrome://tracing. CPU zones only: the GPU profiler has no start times to place.
        std::vector<CpuFrameCapture> frames;
        CopyCpuFrames(maxFrames, frames);
        if (frames.empty()) {
            error = "no captured frames";
            return false;
        }
        std::error_code ec;
        if (path.has_parent_path()) {
            std::filesystem::create_directories(path.parent_path(), ec);
        }
        std::ofstream out(path, std::ios::binary);
        if (!out) {
            error = "cannot open " + path.string();
            return false;
        }
        const int64_t base = frames.front().beginTicks;
        const auto us = [base](int64_t ticks) { return CpuTicksToMs(ticks - base) * 1000.0; };
        out << "{\"displayTimeUnit\":\"ms\",\"traceEvents\":[\n";
        bool first = true;
        char line[512] = {};
        const auto emit = [&](const char* text) {
            out << (first ? "" : ",\n") << text;
            first = false;
        };
        const uint32_t threads = GetCpuThreadCount();
        for (uint32_t t = 0; t < threads; ++t) {
            std::snprintf(line, sizeof(line), "{\"ph\":\"M\",\"name\":\"thread_name\",\"pid\":1,\"tid\":%u,\"args\":{\"name\":\"%s\"}}",
                          t, JsonEscape(GetCpuThreadName(t)).c_str());
            emit(line);
        }
        for (const CpuFrameCapture& frame : frames) {
            std::snprintf(line, sizeof(line),
                          "{\"ph\":\"X\",\"name\":\"Frame %llu\",\"cat\":\"frame\",\"pid\":1,\"tid\":%u,\"ts\":%.3f,\"dur\":%.3f}",
                          static_cast<unsigned long long>(frame.frameIndex), threads, us(frame.beginTicks),
                          us(frame.endTicks) - us(frame.beginTicks));
            emit(line);
            for (const CpuZone& zone : frame.zones) {
                std::snprintf(line, sizeof(line),
                              "{\"ph\":\"X\",\"name\":\"%s\",\"cat\":\"cpu\",\"pid\":1,\"tid\":%u,\"ts\":%.3f,\"dur\":%.3f}",
                              JsonEscape(ZoneName(zone.nameId)).c_str(), zone.threadIndex, us(zone.beginTicks),
                              us(zone.endTicks) - us(zone.beginTicks));
                emit(line);
            }
        }
        std::snprintf(line, sizeof(line), "{\"ph\":\"M\",\"name\":\"thread_name\",\"pid\":1,\"tid\":%u,\"args\":{\"name\":\"Frames\"}}",
                      threads);
        emit(line);
        out << "\n]}\n";
        if (!out) {
            error = "write failed";
            return false;
        }
        return true;
    }

    std::string FrameProfilerView::StatusText(uint32_t top)
    {
        std::vector<CpuFrameCapture> frames;
        CopyCpuFrames(kMaxCpuFrames, frames);
        std::string text = std::string("capture=") + (IsCpuCaptureEnabled() ? "on" : "off") + " frames=" + std::to_string(frames.size());
        if (frames.empty()) {
            return text;
        }
        double sum = 0.0;
        double maxMs = 0.0;
        uint32_t dropped = 0;
        for (const CpuFrameCapture& frame : frames) {
            const double ms = CpuTicksToMs(frame.endTicks - frame.beginTicks);
            sum += ms;
            maxMs = (std::max)(maxMs, ms);
            dropped += frame.droppedZones;
        }
        const double count = static_cast<double>(frames.size());
        char head[160] = {};
        std::snprintf(head, sizeof(head), " cpuFrameAvgMs=%.3f cpuFrameMaxMs=%.3f zonesLast=%zu dropped=%u threads=%u", sum / count,
                      maxMs, frames.back().zones.size(), dropped, GetCpuThreadCount());
        text += head;
        text += "\n  CPU zones (inclusive, per frame avg over the kept frames):";
        const std::vector<ZoneStat> zones = AggregateZones(frames);
        for (size_t i = 0; i < zones.size() && i < top; ++i) {
            char item[192] = {};
            std::snprintf(item, sizeof(item), "\n    %-28s avgMs=%.3f maxMs=%.3f callsPerFrame=%.1f",
                          ZoneName(zones[i].nameId).c_str(), zones[i].totalMs / count, zones[i].maxMs,
                          static_cast<double>(zones[i].calls) / count);
            text += item;
        }
        std::vector<PassStat> passes = AggregatePasses();
        std::sort(passes.begin(), passes.end(), [](const PassStat& a, const PassStat& b) { return a.avgMs > b.avgMs; });
        text += "\n  GPU passes (samples=" + std::to_string(m_gpu.size()) + "):";
        for (size_t i = 0; i < passes.size() && i < top; ++i) {
            char item[192] = {};
            std::snprintf(item, sizeof(item), "\n    %-28s avgMs=%.3f maxMs=%.3f latestMs=%.3f", passes[i].name.c_str(),
                          passes[i].avgMs, passes[i].maxMs, passes[i].latestMs);
            text += item;
        }
        return text;
    }

    std::string FrameProfilerView::Command(const std::vector<std::string>& args, const std::filesystem::path& defaultDumpDir)
    {
        using namespace Application::Debug;
        const std::string sub = args.empty() ? "status" : ToLower(args[0]);
        if (sub == "on" || sub == "off") {
            SetCapture(sub == "on");
            return "OK capture=" + sub;
        }
        if (sub == "clear") {
            ClearCpuFrames();
            m_gpu.clear();
            return "OK cleared";
        }
        if (sub == "status") {
            std::map<std::string, std::string> options;
            const std::vector<std::string> rest(args.begin() + (args.empty() ? 0 : 1), args.end());
            if (!ParseKeyValues(rest, { "top" }, options)) {
                return "ERR unknown option (top=N)";
            }
            uint32_t top = 12;
            if (auto it = options.find("top"); it != options.end()) {
                const auto value = ParseUintInRange(it->second, 1, 200);
                if (!value) {
                    return "ERR top must be 1..200";
                }
                top = *value;
            }
            return "OK " + StatusText(top);
        }
        if (sub == "dump") {
            std::filesystem::path path = defaultDumpDir / "perf_trace.json";
            uint32_t frames = kMaxCpuFrames;
            for (size_t i = 1; i < args.size(); ++i) {
                if (ToLower(args[i]).rfind("frames=", 0) == 0) {
                    const auto value = ParseUintInRange(args[i].substr(7), 1, kMaxCpuFrames);
                    if (!value) {
                        return "ERR frames must be 1.." + std::to_string(kMaxCpuFrames);
                    }
                    frames = *value;
                } else {
                    path = args[i];
                }
            }
            std::string error;
            if (!WriteChromeTrace(path, frames, error)) {
                return "ERR " + error;
            }
            m_lastDump = path.string();
            return "OK wrote " + path.string() + " (open in ui.perfetto.dev or chrome://tracing)";
        }
        return "ERR usage: perf.profile on | off | clear | status [top=N] | dump [path.json] [frames=N]";
    }
}
