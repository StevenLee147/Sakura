#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace sakura::ui
{

enum class QaIssueKind : std::uint8_t
{
    InvalidUtf8 = 0,
    ReplacementChar,
    ControlGarble,
    MissingGlyph,
    OutOfViewport,
    DegenerateRect,
    WidgetOverlap,
};

struct QaIssue
{
    QaIssueKind   kind      = QaIssueKind::InvalidUtf8;
    std::string   sourceId;
    std::string   detail;
    std::uint32_t codepoint = 0;
};

struct QaCorpusAuditResult
{
    bool                 ok                = true;
    int                  scannedStrings    = 0;
    int                  checkedCodepoints = 0;
    std::vector<QaIssue> issues;
};

struct QaWidgetRect
{
    std::string id;
    float       x           = 0.0f;
    float       y           = 0.0f;
    float       width       = 0.0f;
    float       height      = 0.0f;
    int         zLayer      = 0;
    std::string parentId;
    bool        interactive = true;
};

struct QaRectAuditResult
{
    bool                 ok             = true;
    int                  checkedWidgets = 0;
    std::vector<QaIssue> issues;
};

class VisualQaInspector
{
public:
    using GlyphSupportFn = std::function<bool(std::uint32_t)>;

    // 内置全场景核心 UI 词条、几何音乐符号与中日韩繁样本语料
    static const std::vector<std::pair<std::string, std::string>>& GetCoreUiCorpus();

    // 校验 UTF-8 合法性、拦截 U+FFFD 替换符与控制乱码，并可选通过回调核验字形覆盖率
    static QaCorpusAuditResult AuditGlyphAndUtf8Corpus(
        std::span<const std::pair<std::string, std::string>> entries,
        const GlyphSupportFn& hasGlyph = {});

    // 扫描曲库目录下所有 info.json 与谱面歌词/书签原始字节并执行 UTF-8 + 字形覆盖审计
    static QaCorpusAuditResult AuditChartsDirectory(
        const std::filesystem::path& chartsRoot,
        const GlyphSupportFn& hasGlyph = {});

    // 同层可交互控件几何边界与防碰撞审计（容差默认 1e-4f）
    static QaRectAuditResult AuditInteractiveRects(
        std::span<const QaWidgetRect> widgets,
        float overlapTolerance = 1e-4f);
};

} // namespace sakura::ui
