// visual_qa_inspector.cpp — Strict UTF-8 / glyph coverage & interactive layout geometry QA gate (zero SDL dependency)

#include "ui/visual_qa_inspector.h"
#include "utils/utf8_path.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace sakura::ui
{

namespace
{

namespace fs = std::filesystem;
using json   = nlohmann::json;

std::string FormatCodepointHex(std::uint32_t cp)
{
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "U+%04X", static_cast<unsigned int>(cp));
    return std::string(buf);
}

std::string FormatByteHex(std::uint8_t b)
{
    char buf[8]{};
    std::snprintf(buf, sizeof(buf), "0x%02X", static_cast<unsigned int>(b));
    return std::string(buf);
}

constexpr bool IsContinuationByte(std::uint8_t b) noexcept
{
    return (b & 0xC0U) == 0x80U;
}

constexpr bool IsControlGarbleCodepoint(std::uint32_t cp) noexcept
{
    if (cp < 0x20U)
    {
        return cp != 0x09U && cp != 0x0AU && cp != 0x0DU;
    }
    return cp >= 0x7FU && cp <= 0x9FU;
}

constexpr bool IsPrintableGlyphTarget(std::uint32_t cp) noexcept
{
    return cp > 0x20U && cp != 0x00A0U && cp != 0x3000U && cp != 0xFEFFU;
}

std::size_t ConsumeContinuationRun(std::string_view bytes, std::size_t start, std::size_t maxCount) noexcept
{
    std::size_t consumed = 0U;
    while (consumed < maxCount && (start + consumed) < bytes.size() &&
           IsContinuationByte(static_cast<std::uint8_t>(bytes[start + consumed])))
    {
        ++consumed;
    }
    return consumed;
}

bool ReadRawBinaryViaIfstream(const fs::path& filePath, std::string& outBytes)
{
    outBytes.clear();
    std::ifstream stream(filePath, std::ios::binary);
    if (!stream.is_open())
    {
        return false;
    }

    char buffer[8192];
    while (stream.read(buffer, static_cast<std::streamsize>(sizeof(buffer))) || stream.gcount() > 0)
    {
        if (stream.bad())
        {
            outBytes.clear();
            return false;
        }
        outBytes.append(buffer, static_cast<std::size_t>(stream.gcount()));
    }

    if (stream.bad())
    {
        outBytes.clear();
        return false;
    }
    return true;
}

bool IsSafeRelativeChartFile(std::string_view relUtf8)
{
    if (relUtf8.empty())
    {
        return false;
    }
    if (relUtf8.front() == '/' || relUtf8.front() == '\\' || relUtf8.find(':') != std::string_view::npos)
    {
        return false;
    }

    const fs::path relPath = sakura::utils::Utf8ToPath(relUtf8);
    if (relPath.empty() || relPath.is_absolute() || relPath.has_root_name() || relPath.has_root_directory())
    {
        return false;
    }
    for (const auto& part : relPath)
    {
        if (part == "..")
        {
            return false;
        }
    }
    return true;
}

std::string MakeRelativeSourceId(const fs::path& chartsRoot, const fs::path& filePath)
{
    std::error_code ec;
    const fs::path rel = fs::relative(filePath, chartsRoot, ec);
    if (!ec && !rel.empty())
    {
        const std::string relStr = sakura::utils::PathToGenericUtf8(rel);
        if (!relStr.empty() && !relStr.starts_with(".."))
        {
            return relStr;
        }
    }
    const fs::path lexRel = filePath.lexically_relative(chartsRoot);
    if (!lexRel.empty())
    {
        const std::string lexStr = sakura::utils::PathToGenericUtf8(lexRel);
        if (!lexStr.empty())
        {
            return lexStr;
        }
    }
    return sakura::utils::PathToGenericUtf8(filePath);
}

bool HasIssueOfKind(const std::vector<QaIssue>& issues, QaIssueKind kind) noexcept
{
    for (const auto& issue : issues)
    {
        if (issue.kind == kind)
        {
            return true;
        }
    }
    return false;
}

} // namespace

const std::vector<std::pair<std::string, std::string>>& VisualQaInspector::GetCoreUiCorpus()
{
    static const std::vector<std::pair<std::string, std::string>> kCorpus = {
        { "ui.brand.header",        "Sakura-樱 · 混合模式音乐节奏游戏" },
        { "ui.symbols.core",        "★☆▶⏸■♪✓✕⚠●○◌◎✦◆←→↑↓" },
        { "ui.nav.hub",             "主菜单 · 选歌 · 在线谱面市场 · 樱华道场 · 竞技场 · 谱面工坊 · 设置" },
        { "ui.gameplay.judgements", "PERFECT · GREAT · GOOD · BAD · MISS · FULL COMBO · ALL PERFECT" },
        { "ui.gameplay.hud",        "✦ SAKURA BLOOM · 满开 · LIFE · SCORE · ACCURACY · MAX COMBO" },
        { "ui.gameplay.timing",     "EARLY / LATE · BPM · OFFSET · AUTO PLAY · PRACTICE" },
        { "ui.difficulty.labels",   "Easy · Normal · Hard · Expert · Master · Lv.15.0" },
        { "ui.editor.controls",     "新建谱面向导 · 保存谱面 · 导出 · 发布 · 预览 · 撤销 · 重做 · 谱面诊断" },
        { "ui.result.metrics",      "演奏结算 · 总成绩 · 平均准确率 · 剩余生命 · 个人最佳认定记录" },
        { "cjk.zh_hans.dojo",       "樱华道场" },
        { "cjk.zh_hans.moonlit",    "月夜流光" },
        { "cjk.ja.sakura_no_uta",   "桜ノ詩" },
        { "cjk.zh_hant.splendor",   "櫻華絢爛" },
        { "cjk.ko.moonlit_sakura",  "달빛벚꽃" },
        { "cjk.ja.kana_lyric",      "残樱狂想曲 · 初音ミク · 夜露が弦の上で静かに煌めく" },
    };
    return kCorpus;
}

QaCorpusAuditResult VisualQaInspector::AuditGlyphAndUtf8Corpus(
    std::span<const std::pair<std::string, std::string>> entries,
    const GlyphSupportFn& hasGlyph)
{
    QaCorpusAuditResult result{};
    const bool checkGlyphs = static_cast<bool>(hasGlyph);

    for (const auto& [sourceId, text] : entries)
    {
        ++result.scannedStrings;
        const std::string_view bytes(text);
        const std::size_t n = bytes.size();
        std::size_t i = 0U;

        while (i < n)
        {
            const auto b0 = static_cast<std::uint8_t>(bytes[i]);
            std::uint32_t cp = 0U;
            std::size_t step = 0U;

            if (b0 <= 0x7FU)
            {
                cp   = static_cast<std::uint32_t>(b0);
                step = 1U;
            }
            else if (b0 >= 0x80U && b0 <= 0xBFU)
            {
                result.ok = false;
                result.issues.push_back(QaIssue{
                    QaIssueKind::InvalidUtf8,
                    sourceId,
                    "Unexpected UTF-8 continuation byte " + FormatByteHex(b0) +
                        " at byte offset " + std::to_string(i),
                    0U
                });
                ++i;
                continue;
            }
            else if (b0 == 0xC0U || b0 == 0xC1U)
            {
                result.ok = false;
                result.issues.push_back(QaIssue{
                    QaIssueKind::InvalidUtf8,
                    sourceId,
                    "Overlong 2-byte UTF-8 lead byte " + FormatByteHex(b0) +
                        " at byte offset " + std::to_string(i),
                    0U
                });
                i += 1U + ConsumeContinuationRun(bytes, i + 1U, 1U);
                continue;
            }
            else if (b0 >= 0xC2U && b0 <= 0xDFU)
            {
                if (i + 1U >= n)
                {
                    result.ok = false;
                    result.issues.push_back(QaIssue{
                        QaIssueKind::InvalidUtf8,
                        sourceId,
                        "Truncated 2-byte UTF-8 sequence starting with " + FormatByteHex(b0) +
                            " at byte offset " + std::to_string(i),
                        0U
                    });
                    ++i;
                    continue;
                }
                const auto b1 = static_cast<std::uint8_t>(bytes[i + 1U]);
                if (!IsContinuationByte(b1))
                {
                    result.ok = false;
                    result.issues.push_back(QaIssue{
                        QaIssueKind::InvalidUtf8,
                        sourceId,
                        "Invalid continuation byte " + FormatByteHex(b1) +
                            " in 2-byte UTF-8 sequence at byte offset " + std::to_string(i),
                        0U
                    });
                    ++i;
                    continue;
                }
                cp   = ((static_cast<std::uint32_t>(b0) & 0x1FU) << 6U) |
                       (static_cast<std::uint32_t>(b1) & 0x3FU);
                step = 2U;
            }
            else if (b0 >= 0xE0U && b0 <= 0xEFU)
            {
                if (i + 1U >= n)
                {
                    result.ok = false;
                    result.issues.push_back(QaIssue{
                        QaIssueKind::InvalidUtf8,
                        sourceId,
                        "Truncated 3-byte UTF-8 sequence starting with " + FormatByteHex(b0) +
                            " at byte offset " + std::to_string(i),
                        0U
                    });
                    ++i;
                    continue;
                }
                const auto b1 = static_cast<std::uint8_t>(bytes[i + 1U]);
                if (!IsContinuationByte(b1))
                {
                    result.ok = false;
                    result.issues.push_back(QaIssue{
                        QaIssueKind::InvalidUtf8,
                        sourceId,
                        "Invalid continuation byte " + FormatByteHex(b1) +
                            " in 3-byte UTF-8 sequence at byte offset " + std::to_string(i),
                        0U
                    });
                    ++i;
                    continue;
                }
                if (b0 == 0xE0U && b1 < 0xA0U)
                {
                    result.ok = false;
                    result.issues.push_back(QaIssue{
                        QaIssueKind::InvalidUtf8,
                        sourceId,
                        "Overlong 3-byte UTF-8 sequence at byte offset " + std::to_string(i),
                        0U
                    });
                    i += 2U + ConsumeContinuationRun(bytes, i + 2U, 1U);
                    continue;
                }
                if (b0 == 0xEDU && b1 >= 0xA0U)
                {
                    result.ok = false;
                    result.issues.push_back(QaIssue{
                        QaIssueKind::InvalidUtf8,
                        sourceId,
                        "UTF-16 surrogate codepoint encoded in UTF-8 at byte offset " + std::to_string(i),
                        0U
                    });
                    i += 2U + ConsumeContinuationRun(bytes, i + 2U, 1U);
                    continue;
                }
                if (i + 2U >= n)
                {
                    result.ok = false;
                    result.issues.push_back(QaIssue{
                        QaIssueKind::InvalidUtf8,
                        sourceId,
                        "Truncated 3-byte UTF-8 sequence at byte offset " + std::to_string(i),
                        0U
                    });
                    i += 2U;
                    continue;
                }
                const auto b2 = static_cast<std::uint8_t>(bytes[i + 2U]);
                if (!IsContinuationByte(b2))
                {
                    result.ok = false;
                    result.issues.push_back(QaIssue{
                        QaIssueKind::InvalidUtf8,
                        sourceId,
                        "Invalid continuation byte " + FormatByteHex(b2) +
                            " in 3-byte UTF-8 sequence at byte offset " + std::to_string(i),
                        0U
                    });
                    i += 2U;
                    continue;
                }
                cp   = ((static_cast<std::uint32_t>(b0) & 0x0FU) << 12U) |
                       ((static_cast<std::uint32_t>(b1) & 0x3FU) << 6U) |
                       (static_cast<std::uint32_t>(b2) & 0x3FU);
                step = 3U;
            }
            else if (b0 >= 0xF0U && b0 <= 0xF4U)
            {
                if (i + 1U >= n)
                {
                    result.ok = false;
                    result.issues.push_back(QaIssue{
                        QaIssueKind::InvalidUtf8,
                        sourceId,
                        "Truncated 4-byte UTF-8 sequence starting with " + FormatByteHex(b0) +
                            " at byte offset " + std::to_string(i),
                        0U
                    });
                    ++i;
                    continue;
                }
                const auto b1 = static_cast<std::uint8_t>(bytes[i + 1U]);
                if (!IsContinuationByte(b1))
                {
                    result.ok = false;
                    result.issues.push_back(QaIssue{
                        QaIssueKind::InvalidUtf8,
                        sourceId,
                        "Invalid continuation byte " + FormatByteHex(b1) +
                            " in 4-byte UTF-8 sequence at byte offset " + std::to_string(i),
                        0U
                    });
                    ++i;
                    continue;
                }
                if (b0 == 0xF0U && b1 < 0x90U)
                {
                    result.ok = false;
                    result.issues.push_back(QaIssue{
                        QaIssueKind::InvalidUtf8,
                        sourceId,
                        "Overlong 4-byte UTF-8 sequence at byte offset " + std::to_string(i),
                        0U
                    });
                    i += 2U + ConsumeContinuationRun(bytes, i + 2U, 2U);
                    continue;
                }
                if (b0 == 0xF4U && b1 >= 0x90U)
                {
                    result.ok = false;
                    result.issues.push_back(QaIssue{
                        QaIssueKind::InvalidUtf8,
                        sourceId,
                        "UTF-8 sequence exceeds U+10FFFF at byte offset " + std::to_string(i),
                        0U
                    });
                    i += 2U + ConsumeContinuationRun(bytes, i + 2U, 2U);
                    continue;
                }
                if (i + 2U >= n)
                {
                    result.ok = false;
                    result.issues.push_back(QaIssue{
                        QaIssueKind::InvalidUtf8,
                        sourceId,
                        "Truncated 4-byte UTF-8 sequence at byte offset " + std::to_string(i),
                        0U
                    });
                    i += 2U;
                    continue;
                }
                const auto b2 = static_cast<std::uint8_t>(bytes[i + 2U]);
                if (!IsContinuationByte(b2))
                {
                    result.ok = false;
                    result.issues.push_back(QaIssue{
                        QaIssueKind::InvalidUtf8,
                        sourceId,
                        "Invalid continuation byte " + FormatByteHex(b2) +
                            " in 4-byte UTF-8 sequence at byte offset " + std::to_string(i),
                        0U
                    });
                    i += 2U;
                    continue;
                }
                if (i + 3U >= n)
                {
                    result.ok = false;
                    result.issues.push_back(QaIssue{
                        QaIssueKind::InvalidUtf8,
                        sourceId,
                        "Truncated 4-byte UTF-8 sequence at byte offset " + std::to_string(i),
                        0U
                    });
                    i += 3U;
                    continue;
                }
                const auto b3 = static_cast<std::uint8_t>(bytes[i + 3U]);
                if (!IsContinuationByte(b3))
                {
                    result.ok = false;
                    result.issues.push_back(QaIssue{
                        QaIssueKind::InvalidUtf8,
                        sourceId,
                        "Invalid continuation byte " + FormatByteHex(b3) +
                            " in 4-byte UTF-8 sequence at byte offset " + std::to_string(i),
                        0U
                    });
                    i += 3U;
                    continue;
                }
                cp   = ((static_cast<std::uint32_t>(b0) & 0x07U) << 18U) |
                       ((static_cast<std::uint32_t>(b1) & 0x3FU) << 12U) |
                       ((static_cast<std::uint32_t>(b2) & 0x3FU) << 6U) |
                       (static_cast<std::uint32_t>(b3) & 0x3FU);
                step = 4U;
            }
            else
            {
                result.ok = false;
                result.issues.push_back(QaIssue{
                    QaIssueKind::InvalidUtf8,
                    sourceId,
                    "Invalid UTF-8 lead byte " + FormatByteHex(b0) +
                        " (> U+10FFFF) at byte offset " + std::to_string(i),
                    0U
                });
                i += 1U + ConsumeContinuationRun(bytes, i + 1U, 5U);
                continue;
            }

            const std::size_t cpOffset = i;
            i += step;
            ++result.checkedCodepoints;

            if (cp == 0xFFFDU)
            {
                result.ok = false;
                result.issues.push_back(QaIssue{
                    QaIssueKind::ReplacementChar,
                    sourceId,
                    "Unicode replacement character U+FFFD at byte offset " + std::to_string(cpOffset),
                    0xFFFDU
                });
                continue;
            }

            if (IsControlGarbleCodepoint(cp))
            {
                result.ok = false;
                result.issues.push_back(QaIssue{
                    QaIssueKind::ControlGarble,
                    sourceId,
                    "Disallowed control character " + FormatCodepointHex(cp) +
                        " at byte offset " + std::to_string(cpOffset),
                    cp
                });
                continue;
            }

            if (checkGlyphs && IsPrintableGlyphTarget(cp) && !hasGlyph(cp))
            {
                result.ok = false;
                result.issues.push_back(QaIssue{
                    QaIssueKind::MissingGlyph,
                    sourceId,
                    "Missing glyph for codepoint " + FormatCodepointHex(cp),
                    cp
                });
            }
        }
    }

    return result;
}

QaCorpusAuditResult VisualQaInspector::AuditChartsDirectory(
    const std::filesystem::path& chartsRoot,
    const GlyphSupportFn& hasGlyph)
{
    QaCorpusAuditResult overall{};

    std::error_code ec;
    if (chartsRoot.empty() || !fs::exists(chartsRoot, ec) || ec || !fs::is_directory(chartsRoot, ec) || ec)
    {
        overall.ok = false;
        overall.issues.push_back(QaIssue{
            QaIssueKind::InvalidUtf8,
            sakura::utils::PathToGenericUtf8(chartsRoot),
            "Charts directory does not exist or is not accessible",
            0U
        });
        return overall;
    }

    std::vector<std::pair<std::string, fs::path>> subDirs;
    for (fs::directory_iterator it(chartsRoot, ec); !ec && it != fs::directory_iterator{}; it.increment(ec))
    {
        std::error_code entryEc;
        if (it->is_directory(entryEc) && !entryEc)
        {
            const fs::path subPath = it->path();
            subDirs.emplace_back(sakura::utils::PathToGenericUtf8(subPath), subPath);
        }
    }

    std::sort(subDirs.begin(), subDirs.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });

    auto mergeCorpusResult = [&overall](const QaCorpusAuditResult& sub)
    {
        if (!sub.ok)
        {
            overall.ok = false;
        }
        overall.scannedStrings    += sub.scannedStrings;
        overall.checkedCodepoints += sub.checkedCodepoints;
        overall.issues.insert(overall.issues.end(), sub.issues.begin(), sub.issues.end());
    };

    for (const auto& [subKey, subDir] : subDirs)
    {
        (void)subKey;
        const fs::path infoPath = subDir / sakura::utils::Utf8ToPath("info.json");
        std::error_code infoEc;
        if (!fs::is_regular_file(infoPath, infoEc) || infoEc)
        {
            continue;
        }

        const std::string infoSourceId = MakeRelativeSourceId(chartsRoot, infoPath);
        std::string rawInfoBytes;
        if (!ReadRawBinaryViaIfstream(infoPath, rawInfoBytes))
        {
            overall.ok = false;
            overall.issues.push_back(QaIssue{
                QaIssueKind::InvalidUtf8,
                infoSourceId,
                "Failed to read info.json raw bytes",
                0U
            });
            continue;
        }

        const std::pair<std::string, std::string> rawInfoEntry{ infoSourceId, rawInfoBytes };
        const QaCorpusAuditResult rawInfoAudit =
            AuditGlyphAndUtf8Corpus(std::span<const std::pair<std::string, std::string>>(&rawInfoEntry, 1U), {});

        if (HasIssueOfKind(rawInfoAudit.issues, QaIssueKind::InvalidUtf8))
        {
            mergeCorpusResult(rawInfoAudit);
            continue;
        }

        json infoJson;
        try
        {
            infoJson = json::parse(rawInfoBytes);
        }
        catch (const std::exception& e)
        {
            if (!rawInfoAudit.ok)
            {
                mergeCorpusResult(rawInfoAudit);
            }
            else
            {
                overall.ok = false;
                overall.issues.push_back(QaIssue{
                    QaIssueKind::InvalidUtf8,
                    infoSourceId,
                    std::string("Malformed JSON in info.json: ") + e.what(),
                    0U
                });
            }
            continue;
        }

        if (!infoJson.is_object())
        {
            if (!rawInfoAudit.ok)
            {
                mergeCorpusResult(rawInfoAudit);
            }
            else
            {
                overall.ok = false;
                overall.issues.push_back(QaIssue{
                    QaIssueKind::InvalidUtf8,
                    infoSourceId,
                    "info.json root value must be a JSON object",
                    0U
                });
            }
            continue;
        }

        std::vector<std::pair<std::string, std::string>> infoFields;
        for (const char* fieldName : { "id", "title", "artist", "charter", "source" })
        {
            if (infoJson.contains(fieldName) && infoJson[fieldName].is_string())
            {
                infoFields.emplace_back(
                    infoSourceId + ":" + fieldName,
                    infoJson[fieldName].get<std::string>());
            }
        }

        if (infoJson.contains("tags") && infoJson["tags"].is_array())
        {
            const auto& tags = infoJson["tags"];
            for (std::size_t tIdx = 0U; tIdx < tags.size(); ++tIdx)
            {
                if (tags[tIdx].is_string())
                {
                    infoFields.emplace_back(
                        infoSourceId + ":tags[" + std::to_string(tIdx) + "]",
                        tags[tIdx].get<std::string>());
                }
            }
        }

        std::vector<std::string> diffFiles;
        std::set<std::string> seenDiffFiles;
        if (infoJson.contains("difficulties") && infoJson["difficulties"].is_array())
        {
            const auto& diffs = infoJson["difficulties"];
            for (std::size_t dIdx = 0U; dIdx < diffs.size(); ++dIdx)
            {
                const auto& diff = diffs[dIdx];
                if (!diff.is_object())
                {
                    continue;
                }
                if (diff.contains("name") && diff["name"].is_string())
                {
                    infoFields.emplace_back(
                        infoSourceId + ":difficulties[" + std::to_string(dIdx) + "].name",
                        diff["name"].get<std::string>());
                }

                std::string chartFileName;
                if (diff.contains("chart_file") && diff["chart_file"].is_string())
                {
                    chartFileName = diff["chart_file"].get<std::string>();
                }
                else if (diff.contains("chartFile") && diff["chartFile"].is_string())
                {
                    chartFileName = diff["chartFile"].get<std::string>();
                }
                else if (diff.contains("file") && diff["file"].is_string())
                {
                    chartFileName = diff["file"].get<std::string>();
                }

                if (!chartFileName.empty() && seenDiffFiles.insert(chartFileName).second)
                {
                    diffFiles.push_back(std::move(chartFileName));
                }
            }
        }

        const QaCorpusAuditResult infoFieldAudit = AuditGlyphAndUtf8Corpus(infoFields, hasGlyph);
        mergeCorpusResult(infoFieldAudit);
        if (!rawInfoAudit.ok)
        {
            overall.ok = false;
            for (const auto& rawIssue : rawInfoAudit.issues)
            {
                if (!HasIssueOfKind(infoFieldAudit.issues, rawIssue.kind))
                {
                    overall.issues.push_back(rawIssue);
                }
            }
        }

        for (const std::string& chartFileName : diffFiles)
        {
            if (!IsSafeRelativeChartFile(chartFileName))
            {
                continue;
            }

            const fs::path diffPath = subDir / sakura::utils::Utf8ToPath(chartFileName);
            std::error_code diffEc;
            if (!fs::is_regular_file(diffPath, diffEc) || diffEc)
            {
                continue;
            }

            const std::string diffSourceId = MakeRelativeSourceId(chartsRoot, diffPath);
            std::string rawDiffBytes;
            if (!ReadRawBinaryViaIfstream(diffPath, rawDiffBytes))
            {
                overall.ok = false;
                overall.issues.push_back(QaIssue{
                    QaIssueKind::InvalidUtf8,
                    diffSourceId,
                    "Failed to read difficulty chart JSON raw bytes",
                    0U
                });
                continue;
            }

            const std::pair<std::string, std::string> rawDiffEntry{ diffSourceId, rawDiffBytes };
            const QaCorpusAuditResult rawDiffAudit =
                AuditGlyphAndUtf8Corpus(std::span<const std::pair<std::string, std::string>>(&rawDiffEntry, 1U), {});

            if (HasIssueOfKind(rawDiffAudit.issues, QaIssueKind::InvalidUtf8))
            {
                mergeCorpusResult(rawDiffAudit);
                continue;
            }

            json diffJson;
            try
            {
                diffJson = json::parse(rawDiffBytes);
            }
            catch (const std::exception& e)
            {
                if (!rawDiffAudit.ok)
                {
                    mergeCorpusResult(rawDiffAudit);
                }
                else
                {
                    overall.ok = false;
                    overall.issues.push_back(QaIssue{
                        QaIssueKind::InvalidUtf8,
                        diffSourceId,
                        std::string("Malformed JSON in difficulty chart: ") + e.what(),
                        0U
                    });
                }
                continue;
            }

            if (!diffJson.is_object())
            {
                if (!rawDiffAudit.ok)
                {
                    mergeCorpusResult(rawDiffAudit);
                }
                continue;
            }

            std::vector<std::pair<std::string, std::string>> diffFields;
            if (diffJson.contains("lyrics") && diffJson["lyrics"].is_array())
            {
                const auto& lyrics = diffJson["lyrics"];
                for (std::size_t lIdx = 0U; lIdx < lyrics.size(); ++lIdx)
                {
                    const auto& ly = lyrics[lIdx];
                    if (!ly.is_object())
                    {
                        continue;
                    }
                    if (ly.contains("text") && ly["text"].is_string())
                    {
                        diffFields.emplace_back(
                            diffSourceId + ":lyrics[" + std::to_string(lIdx) + "].text",
                            ly["text"].get<std::string>());
                    }
                    if (ly.contains("translation") && ly["translation"].is_string())
                    {
                        diffFields.emplace_back(
                            diffSourceId + ":lyrics[" + std::to_string(lIdx) + "].translation",
                            ly["translation"].get<std::string>());
                    }
                    if (ly.contains("sub_text") && ly["sub_text"].is_string())
                    {
                        diffFields.emplace_back(
                            diffSourceId + ":lyrics[" + std::to_string(lIdx) + "].sub_text",
                            ly["sub_text"].get<std::string>());
                    }
                }
            }

            if (diffJson.contains("bookmarks") && diffJson["bookmarks"].is_array())
            {
                const auto& bookmarks = diffJson["bookmarks"];
                for (std::size_t bIdx = 0U; bIdx < bookmarks.size(); ++bIdx)
                {
                    const auto& bm = bookmarks[bIdx];
                    if (!bm.is_object())
                    {
                        continue;
                    }
                    if (bm.contains("label") && bm["label"].is_string())
                    {
                        diffFields.emplace_back(
                            diffSourceId + ":bookmarks[" + std::to_string(bIdx) + "].label",
                            bm["label"].get<std::string>());
                    }
                }
            }

            const QaCorpusAuditResult diffFieldAudit = AuditGlyphAndUtf8Corpus(diffFields, hasGlyph);
            mergeCorpusResult(diffFieldAudit);
            if (!rawDiffAudit.ok)
            {
                overall.ok = false;
                for (const auto& rawIssue : rawDiffAudit.issues)
                {
                    if (!HasIssueOfKind(diffFieldAudit.issues, rawIssue.kind))
                    {
                        overall.issues.push_back(rawIssue);
                    }
                }
            }
        }
    }

    return overall;
}

QaRectAuditResult VisualQaInspector::AuditInteractiveRects(
    std::span<const QaWidgetRect> widgets,
    float overlapTolerance)
{
    QaRectAuditResult result{};
    const float tol = (std::isfinite(overlapTolerance) && overlapTolerance >= 0.0f)
                          ? overlapTolerance
                          : 1e-4f;

    std::vector<std::size_t> validInteractiveIndices;
    validInteractiveIndices.reserve(widgets.size());

    for (std::size_t i = 0U; i < widgets.size(); ++i)
    {
        const QaWidgetRect& w = widgets[i];
        if (!w.interactive)
        {
            continue;
        }

        ++result.checkedWidgets;
        const std::string widgetLabel = w.id.empty() ? ("#" + std::to_string(i)) : w.id;

        const bool coordsFinite = std::isfinite(w.x) && std::isfinite(w.y) &&
                                  std::isfinite(w.width) && std::isfinite(w.height);
        if (!coordsFinite || w.width <= 0.0f || w.height <= 0.0f)
        {
            result.ok = false;
            result.issues.push_back(QaIssue{
                QaIssueKind::DegenerateRect,
                widgetLabel,
                "Interactive widget has non-finite or non-positive geometry",
                0U
            });
            continue;
        }

        if (w.x < -tol || w.y < -tol ||
            (w.x + w.width) > (1.0f + tol) ||
            (w.y + w.height) > (1.0f + tol))
        {
            result.ok = false;
            result.issues.push_back(QaIssue{
                QaIssueKind::OutOfViewport,
                widgetLabel,
                "Interactive widget exceeds normalized [0, 1] viewport bounds",
                0U
            });
        }

        validInteractiveIndices.push_back(i);
    }

    for (std::size_t aPos = 0U; aPos < validInteractiveIndices.size(); ++aPos)
    {
        const std::size_t i   = validInteractiveIndices[aPos];
        const QaWidgetRect& a = widgets[i];

        for (std::size_t bPos = aPos + 1U; bPos < validInteractiveIndices.size(); ++bPos)
        {
            const std::size_t j   = validInteractiveIndices[bPos];
            const QaWidgetRect& b = widgets[j];

            if (a.zLayer != b.zLayer)
            {
                continue;
            }

            const bool aIsChildOfB = !a.parentId.empty() && !b.id.empty() && (a.parentId == b.id);
            const bool bIsChildOfA = !b.parentId.empty() && !a.id.empty() && (b.parentId == a.id);
            if (aIsChildOfB || bIsChildOfA)
            {
                continue;
            }

            const float ix = std::min(a.x + a.width, b.x + b.width) - std::max(a.x, b.x);
            const float iy = std::min(a.y + a.height, b.y + b.height) - std::max(a.y, b.y);
            if (ix > tol && iy > tol)
            {
                result.ok = false;
                const std::string labelA = a.id.empty() ? ("#" + std::to_string(i)) : a.id;
                const std::string labelB = b.id.empty() ? ("#" + std::to_string(j)) : b.id;

                char detailBuf[256]{};
                std::snprintf(
                    detailBuf,
                    sizeof(detailBuf),
                    "Interactive widgets '%s' and '%s' overlap on zLayer=%d (ix=%.6f, iy=%.6f)",
                    labelA.c_str(),
                    labelB.c_str(),
                    a.zLayer,
                    static_cast<double>(ix),
                    static_cast<double>(iy));

                result.issues.push_back(QaIssue{
                    QaIssueKind::WidgetOverlap,
                    labelA + " <-> " + labelB,
                    std::string(detailBuf),
                    0U
                });
            }
        }
    }

    return result;
}

} // namespace sakura::ui
