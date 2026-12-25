#include "text_layout.h"

#include "../data/static_text.h"
#include "../edit/image_blur.h"

#include <QFontDatabase>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QHash>
#include <QImage>
#include <QPainter>
#include <QRawFont>
#include <QScreen>
#include <QSettings>

#include <algorithm>
#include <cmath>
#include <cmath>
#include <cstdlib>
#include <string>
#include <cstring>

namespace TextLayout
{

namespace
{

/// Text leaves two pixels between the box and the glyphs on every side.
const double kGutter = 2.0;

struct Face
{
    QString family;
    /// The installed face the name is, by Qt's style name ("Black",
    /// "Narrow Bold"); empty when only the family was found.
    QString styleName;
    bool bold = false;
    bool italic = false;
    /// For a face not found by name: the weight its style says (0, none
    /// said) and whether it is a narrow one.
    int weight = 0;
    bool narrow = false;
    /// Whether the family itself is installed, rather than mapped or
    /// standing in.
    bool installed = true;
};

QHash<QString, Face>& faceCache()
{
    static QHash<QString, Face> cache;
    return cache;
}

QHash<QString, QString>& symbolFonts()
{
    static QHash<QString, QString> fonts;
    return fonts;
}

QHash<QString, QString>& mapping()
{
    static QHash<QString, QString> map = []() {
        QHash<QString, QString> read;
        QSettings settings;
        settings.beginGroup("fontMapping");
        for (const QString& key : settings.childKeys())
            read.insert(QString(key).replace("%2F", "/"), settings.value(key).toString());
        settings.endGroup();
        return read;
    }();
    return map;
}

/// An installed font drawn with exactly the same widths as \a family
/// (metric-compatible), to stand in for it; empty when there is none.
QString metricTwin(const QString& family, const QStringList& installed)
{
    static const QHash<QString, QStringList> twins = {
        {"arial", {"Liberation Sans", "Arimo"}},
        {"helvetica", {"Liberation Sans", "Arimo"}},
        {"arial narrow", {"Liberation Sans Narrow"}},
        {"times new roman", {"Liberation Serif", "Tinos"}},
        {"times", {"Liberation Serif", "Tinos"}},
        {"courier new", {"Liberation Mono", "Cousine"}},
        {"courier", {"Liberation Mono", "Cousine"}},
        {"calibri", {"Carlito"}},
        {"cambria", {"Caladea"}},
        {"georgia", {"Gelasio"}},
    };
    for (const QString& candidate : twins.value(family.toLower()))
        if (installed.contains(candidate, Qt::CaseInsensitive))
            return candidate;
    return QString();
}

/// A font's PostScript name (ArialMT, Arial-Black), from its name table;
/// empty when the font does not say.
QString postScriptNameOf(const QFont& font)
{
    const QByteArray table = QRawFont::fromFont(font).fontTable("name");
    const auto u16 = [&table](int at) {
        return at >= 0 && at + 1 < table.size()
            ? (static_cast<quint8>(table[at]) << 8) | static_cast<quint8>(table[at + 1]) : 0;
    };
    const int count = u16(2);
    const int strings = u16(4);
    for (int i = 0; i < count; ++i)
    {
        const int record = 6 + i * 12;
        if (record + 12 > table.size() || u16(record + 6) != 6)
            continue;
        const int platform = u16(record);
        const QByteArray bytes = table.mid(strings + u16(record + 10), u16(record + 8));
        if (platform == 1)
            return QString::fromLatin1(bytes);
        QString name;
        for (int k = 0; k + 1 < bytes.size(); k += 2)
            name += QChar((static_cast<quint8>(bytes[k]) << 8) | static_cast<quint8>(bytes[k + 1]));
        return name;
    }
    return QString();
}

QString compact(const QString& name)
{
    return QString(name).remove(' ').toLower();
}

/// The installed family and style whose PostScript name is \a face
/// (Arial-Black is Arial's Black, ArialNarrow-Bold its Narrow Bold), looked
/// for among the families the name starts with, the shortest first.
bool findInstalledFace(const QString& face, QString& family, QString& style)
{
    const int dash = face.indexOf('-');
    const QString start = compact(dash < 0 ? face : face.left(dash));
    QStringList candidates;
    for (const QString& installed : QFontDatabase::families())
    {
        const QString c = compact(installed);
        if (!c.isEmpty() && start.startsWith(c))
            candidates.append(installed);
    }
    std::stable_sort(candidates.begin(), candidates.end(),
        [](const QString& a, const QString& b) { return a.length() < b.length(); });
    for (const QString& candidate : candidates)
        for (const QString& candidateStyle : QFontDatabase::styles(candidate))
            if (postScriptName(candidate, candidateStyle).compare(face, Qt::CaseInsensitive) == 0)
            {
                family = candidate;
                style = candidateStyle;
                return true;
            }
    return false;
}

/// How heavy a style's name says it is, as a QFont weight; 0 when it does
/// not say.
int weightOfStyle(const QString& style)
{
    const QString s = compact(style);
    static const std::pair<const char*, int> weights[] = {{"extrablack", 950}, {"ultrablack", 950}, {"black", 900},
        {"heavy", 900}, {"extrabold", 800}, {"ultrabold", 800}, {"semibold", 600}, {"demibold", 600}, {"bold", 700},
        {"medium", 500}, {"semilight", 350}, {"extralight", 200}, {"ultralight", 200}, {"light", 300}, {"thin", 100}};
    for (const auto& [word, weight] : weights)
        if (s.contains(word))
            return weight;
    return 0;
}

/// FLA files carry PostScript-style names: the family run together, then a
/// dash and the style, with MT or PS tacked on by the foundry. Taking that
/// apart gives a family Qt can find.
Face resolveFace(const QString& face)
{
    QHash<QString, Face>& cache = faceCache();
    const auto cached = cache.find(face);
    if (cached != cache.end())
        return cached.value();

    // A font symbol: its font, by name.
    if (face.endsWith('*'))
    {
        const QString font = symbolFonts().value(face.left(face.length() - 1));
        if (!font.isEmpty() && !font.endsWith('*'))
        {
            const Face resolved = resolveFace(font);
            cache.insert(face, resolved);
            return resolved;
        }
    }

    Face result;
    // The name of a face that is installed: that face, exactly.
    if (findInstalledFace(face, result.family, result.styleName))
    {
        result.bold = weightOfStyle(result.styleName) >= 600;
        result.italic = result.styleName.contains("Italic", Qt::CaseInsensitive) ||
            result.styleName.contains("Oblique", Qt::CaseInsensitive);
        cache.insert(face, result);
        return result;
    }

    QString family = face;
    QString style;
    const int dash = face.indexOf('-');
    if (dash >= 0)
    {
        family = face.left(dash);
        style = face.mid(dash + 1);
    }

    for (const char* suffix : {"PSMT", "MT", "PS"})
    {
        if (family.endsWith(suffix) && family.length() > static_cast<int>(strlen(suffix)))
        {
            family.chop(static_cast<int>(strlen(suffix)));
            break;
        }
    }

    // ArialNarrow -> Arial Narrow, TimesNewRoman -> Times New Roman.
    QString spaced;
    for (int i = 0; i < family.length(); ++i)
    {
        const QChar c = family[i];
        if (i > 0 && c.isUpper() && family[i - 1].isLower())
            spaced += ' ';
        spaced += c;
    }

    result.bold = style.contains("Bold", Qt::CaseInsensitive) || family.endsWith("Bold");
    result.italic = style.contains("Italic", Qt::CaseInsensitive) ||
        style.contains("Oblique", Qt::CaseInsensitive);
    // Black, Light, Semibold and the rest, as a weight, for a family that
    // has such a face under another name.
    QString styleWords = style;
    for (const char* suffix : {"PSMT", "MT", "PS"})
    {
        if (styleWords.endsWith(suffix))
        {
            styleWords.chop(static_cast<int>(strlen(suffix)));
            break;
        }
    }
    result.weight = weightOfStyle(styleWords);
    result.narrow = styleWords.contains("Narrow", Qt::CaseInsensitive) ||
        styleWords.contains("Condensed", Qt::CaseInsensitive);

    const QStringList families = QFontDatabase::families();
    const QString mapped = mapping().value(face);
    QString twin = metricTwin(spaced, families);
    if (twin.isEmpty())
        twin = metricTwin(family, families);
    if (families.contains(spaced, Qt::CaseInsensitive))
        result.family = spaced;
    else if (families.contains(family, Qt::CaseInsensitive))
        result.family = family;
    else if (!mapped.isEmpty())
        result.family = mapped;
    else if (!twin.isEmpty())
        result.family = twin;
    else
        result.family = "Arial";
    // A font with the same widths as the one named lays the text out as it
    // was made, so it is not missing.
    result.installed = families.contains(spaced, Qt::CaseInsensitive) || families.contains(family, Qt::CaseInsensitive) ||
        (mapped.isEmpty() && !twin.isEmpty());

    cache.insert(face, result);
    return result;
}

double logicalDpi()
{
    const QScreen* screen = QGuiApplication::primaryScreen();
    return screen ? screen->logicalDotsPerInch() : 96.0;
}

QColor colorOf(const fla::TextRun& run)
{
    return QColor(run.fillColor[0], run.fillColor[1], run.fillColor[2], run.fillColor[3]);
}

bool isBreak(QChar c)
{
    return c == QChar('\r') || c == QChar('\n');
}

/// A DOMTextAttrs attribute Phoenix keeps as read rather than models
/// (bold, italic, lineSpacing...); empty when the run has none.
std::string keptAttribute(const fla::TextRun& run, const char* name)
{
    for (const auto& attribute : run.extraAttributes)
    {
        if (attribute.first == name)
            return attribute.second;
    }
    return std::string();
}

double keptNumber(const fla::TextRun& run, const char* name)
{
    const std::string value = keptAttribute(run, name);
    return value.empty() ? 0.0 : std::atof(value.c_str());
}

/// How far a superscript or subscript run sits above or below the line's
/// baseline, as a share of its full size.
double baselineShift(const fla::TextRun& run)
{
    const std::string position = keptAttribute(run, "characterPosition");
    const double size = run.size > 0.0 ? run.size : 12.0;
    if (position == "superscript")
        return -0.35 * size;
    if (position == "subscript")
        return 0.15 * size;
    return 0.0;
}

/// Builds the lines, remembering the fonts so the caret and drawing agree.
class Builder
{
public:
    explicit Builder(const fla::StaticText& text)
        : _text(text)
        , _joined(joinedText(text))
    {
        for (const fla::TextRun& run : text.runs)
            _metrics.emplace_back(fontFor(run));
        if (_metrics.empty())
        {
            fla::TextRun fallback;
            _metrics.emplace_back(fontFor(fallback));
        }
    }

    Layout build()
    {
        const double innerWidth = _text.autoExpand ? 0.0 : std::max(0.0, _text.width - 2.0 * kGutter);
        _innerWidth = innerWidth;
        _y = _text.top + kGutter;
        _paragraphStart = true;
        startLine(0, 0);

        int offset = 0;
        for (size_t runIndex = 0; runIndex < _text.runs.size(); ++runIndex)
        {
            const QString runText = QString::fromStdString(_text.runs[runIndex].text);
            const QFontMetricsF& fm = _metrics[runIndex];
            int i = 0;
            while (i < runText.length())
            {
                const QChar c = runText[i];
                if (isBreak(c))
                {
                    noteFont(runIndex);
                    int consumed = 1;
                    if (c == QChar('\r') && i + 1 < runText.length() && runText[i + 1] == QChar('\n'))
                        consumed = 2;
                    finishLine(offset + i, consumed);
                    _paragraphStart = true;
                    i += consumed;
                    // A break that ends the run starts a line of the next.
                    startLine(offset + i, i < runText.length() ? runIndex : runIndex + 1);
                    continue;
                }

                // A word is the non-spaces and the spaces that follow them,
                // which is what wrapping keeps together.
                int end = i;
                while (end < runText.length() && !isBreak(runText[end]) && !runText[end].isSpace())
                    ++end;
                while (end < runText.length() && runText[end].isSpace() && !isBreak(runText[end]))
                    ++end;
                const QString word = runText.mid(i, end - i);
                const double width = fm.horizontalAdvance(word);

                const bool wraps = !_text.autoExpand && innerWidth > 0.0 &&
                    _line.length > 0 && _x + width > lineRoom() + 1.0e-6 &&
                    !word.trimmed().isEmpty();
                if (wraps)
                {
                    finishLine(offset + i, 0);
                    _paragraphStart = false;
                    startLine(offset + i, runIndex);
                }

                append(static_cast<int>(runIndex), offset + i, end - i, width);
                i = end;
            }
            offset += runText.length();
        }
        finishLine(offset, 0);
        if (!_wrapped.empty())
            _wrapped.back() = false;

        // Each line placed in the box by its paragraph's alignment, within
        // its margins: a growing box is as wide as its widest line.
        for (size_t i = 0; i < _lines.size(); ++i)
        {
            Line& line = _lines[i];
            const double room = (_text.autoExpand ? _widest : innerWidth) - _lineInsets[i].first - _lineInsets[i].second;
            double shift = 0.0;
            switch (_alignments[i])
            {
            case fla::TextRun::Alignment::Center:
                shift = (room - line.width) / 2.0;
                break;
            case fla::TextRun::Alignment::Right:
                shift = room - line.width;
                break;
            case fla::TextRun::Alignment::Justify:
                // A wrapped line of a justified paragraph reaches both
                // margins, its spaces sharing the room left; the
                // paragraph's last line stays to the left.
                if (_wrapped[i] && !_text.autoExpand)
                {
                    int spaces = 0;
                    for (const Segment& segment : line.segments)
                        for (const QChar c : _joined.mid(segment.start, segment.length).trimmed())
                            spaces += c.isSpace() ? 1 : 0;
                    if (spaces > 0 && room > line.width)
                    {
                        line.wordSpacing = (room - line.width) / spaces;
                        double carried = 0.0;
                        for (Segment& segment : line.segments)
                        {
                            segment.x += carried;
                            int inside = 0;
                            for (const QChar c : _joined.mid(segment.start, segment.length))
                                inside += c.isSpace() ? 1 : 0;
                            const double grow = inside * line.wordSpacing;
                            segment.width += grow;
                            carried += grow;
                        }
                        line.width = room;
                    }
                }
                break;
            case fla::TextRun::Alignment::Left:
                break;
            }
            shift = std::max(0.0, shift);
            line.x += shift;
            for (Segment& segment : line.segments)
                segment.x += shift;
        }

        Layout result;
        result.lines = _lines;
        const double width = _text.autoExpand ? _widest + 2.0 * kGutter : _text.width;
        (void)width;
        const double height = (_y - _text.top) + kGutter;
        result.bounds = QRectF(_text.left, _text.top, std::max(_text.autoExpand ? _widest + 2.0 * kGutter : _text.width, 2.0 * kGutter), height);
        return result;
    }

private:
    /// The paragraph a line belongs to takes its margins and first-line
    /// indent from the run the line starts in.
    const fla::TextRun* paragraphRun() const
    {
        return _text.runs.empty() ? nullptr : &_text.runs[std::min(_lineRun, _text.runs.size() - 1)];
    }

    /// How wide the line may run before it wraps, inside its margins.
    double lineRoom() const
    {
        return _innerWidth - _inset.first - _inset.second;
    }

    void startLine(int start, size_t runIndex)
    {
        _line = Line();
        _line.start = start;
        _line.top = _y;
        _lineRun = runIndex;
        _inset = {0.0, 0.0};
        if (const fla::TextRun* run = paragraphRun())
        {
            _inset.first = keptNumber(*run, "leftMargin") + (_paragraphStart ? keptNumber(*run, "indent") : 0.0);
            _inset.second = keptNumber(*run, "rightMargin");
        }
        _line.x = _text.left + kGutter + _inset.first;
        _x = 0.0;
        _ascent = 0.0;
        _spacing = 0.0;
    }

    void noteFont(size_t runIndex)
    {
        const size_t index = std::min(runIndex, _metrics.size() - 1);
        const QFontMetricsF& fm = _metrics[index];
        _ascent = std::max(_ascent, fm.ascent());
        // A run's line spacing is the room left between lines, on
        // top of the font's height; without one the font's own spacing
        // stands.
        double spacing = fm.lineSpacing();
        if (index < _text.runs.size())
        {
            const std::string extra = keptAttribute(_text.runs[index], "lineSpacing");
            if (!extra.empty())
                spacing = fm.ascent() + fm.descent() + std::atof(extra.c_str());
        }
        _spacing = std::max(_spacing, spacing);
    }

    void append(int run, int start, int length, double width)
    {
        noteFont(static_cast<size_t>(run));
        if (!_line.segments.empty() && _line.segments.back().run == run &&
            _line.segments.back().start + _line.segments.back().length == start)
        {
            _line.segments.back().length += length;
            _line.segments.back().width += width;
        }
        else
        {
            Segment segment;
            segment.run = run;
            segment.start = start;
            segment.length = length;
            segment.x = _text.left + kGutter + _inset.first + _x;
            segment.width = width;
            _line.segments.push_back(segment);
        }
        _x += width;
        _line.length += length;
    }

    void finishLine(int end, int breakLength)
    {
        // An empty line is as tall as the run it starts in.
        if (_line.segments.empty())
            noteFont(std::min(_lineRun, _metrics.size() - 1));
        _line.length = end - _line.start;
        _line.ascent = _ascent;
        _line.height = _spacing;
        // Spaces a wrapped line ends on take no part in its alignment.
        double trailing = 0.0;
        if (!_line.segments.empty())
        {
            const Segment& last = _line.segments.back();
            const QString characters = _joined.mid(last.start, last.length);
            int spaces = 0;
            while (spaces < characters.length() && characters[characters.length() - 1 - spaces].isSpace())
                ++spaces;
            if (spaces > 0)
                trailing = _metrics[static_cast<size_t>(last.run)].horizontalAdvance(characters.right(spaces));
        }
        _line.width = _x - trailing;
        _lines.push_back(_line);
        // A line takes its paragraph's alignment from the run its characters
        // come from, or the run it starts in when it has none.
        const size_t run = _line.segments.empty() ? _lineRun : static_cast<size_t>(_line.segments.front().run);
        _alignments.push_back(run < _text.runs.size() ? _text.runs[run].alignment : fla::TextRun::Alignment::Left);
        _lineInsets.push_back(_inset);
        _wrapped.push_back(breakLength == 0);
        _widest = std::max(_widest, _x + _inset.first + _inset.second);
        _y += _spacing;
    }

    const fla::StaticText& _text;
    QString _joined;
    std::vector<QFontMetricsF> _metrics;
    std::vector<Line> _lines;
    /// The alignment of each line's paragraph, from the run it starts in.
    std::vector<fla::TextRun::Alignment> _alignments;
    /// Each line's left and right insets (margins, and the indent of a
    /// paragraph's first line), and whether it was wrapped rather than
    /// ended by a return.
    std::vector<std::pair<double, double>> _lineInsets;
    std::vector<bool> _wrapped;
    std::pair<double, double> _inset{0.0, 0.0};
    double _innerWidth = 0.0;
    bool _paragraphStart = true;
    size_t _lineRun = 0;
    Line _line;
    double _x = 0.0;
    double _y = 0.0;
    double _ascent = 0.0;
    double _spacing = 0.0;
    double _widest = 0.0;
};

/// Whether the text runs in columns, and which way they follow each other.
bool isVertical(const fla::StaticText& text, bool* leftToRight = nullptr)
{
    std::string orientation;
    for (const auto& attribute : text.extraAttributes)
        if (attribute.first == "orientation")
            orientation = attribute.second;
    if (leftToRight)
        *leftToRight = orientation == "vertical left to right";
    return orientation.rfind("vertical", 0) == 0;
}

/// One character of vertical text and the cell it stands in.
struct Cell
{
    int index = 0;
    int run = 0;
    QRectF rect;
};

/// Lays vertical text out: each character in a cell as tall as its font,
/// down a column until a return or (in a fixed box) the box's height, the
/// columns side by side as wide as their widest font.
std::vector<Cell> verticalCells(const fla::StaticText& text, QRectF* bounds)
{
    bool leftToRight = false;
    isVertical(text, &leftToRight);
    const QString joined = joinedText(text);
    std::vector<int> runOf;
    for (size_t r = 0; r < text.runs.size(); ++r)
        for (int k = 0; k < QString::fromStdString(text.runs[r].text).length(); ++k)
            runOf.push_back(static_cast<int>(r));
    const double room = text.autoExpand ? 0.0 : std::max(0.0, text.height - 2.0 * kGutter);

    // Columns first, in the order they are read, measured.
    struct Column
    {
        std::vector<Cell> cells;
        double width = 0.0;
        double height = 0.0;
    };
    std::vector<Column> columns(1);
    double y = 0.0;
    for (int i = 0; i < joined.length(); ++i)
    {
        const int run = i < static_cast<int>(runOf.size()) ? runOf[static_cast<size_t>(i)] : 0;
        const fla::TextRun fallback;
        const QFontMetricsF fm(fontFor(text.runs.empty() ? fallback : text.runs[static_cast<size_t>(run)]));
        if (isBreak(joined[i]))
        {
            // The break sits at the column's foot.
            Cell cell{i, run, QRectF(0.0, y, fm.height(), 0.0)};
            columns.back().cells.push_back(cell);
            columns.back().width = std::max(columns.back().width, fm.height());
            columns.emplace_back();
            y = 0.0;
            continue;
        }
        if (room > 0.0 && y > 0.0 && y + fm.height() > room + 1.0e-6)
        {
            columns.emplace_back();
            y = 0.0;
        }
        Cell cell{i, run, QRectF(0.0, y, fm.height(), fm.height())};
        columns.back().cells.push_back(cell);
        columns.back().width = std::max(columns.back().width, fm.height());
        y += fm.height();
        columns.back().height = y;
    }
    for (Column& column : columns)
        if (column.width <= 0.0)
        {
            const fla::TextRun fallback;
            column.width = QFontMetricsF(fontFor(text.runs.empty() ? fallback : text.runs.back())).height();
        }

    double total = 0.0;
    double tallest = 0.0;
    for (const Column& column : columns)
    {
        total += column.width;
        tallest = std::max(tallest, column.height);
    }
    const double width = text.autoExpand ? total + 2.0 * kGutter : text.width;
    const double height = text.autoExpand ? tallest + 2.0 * kGutter : text.height;
    if (bounds)
        *bounds = QRectF(text.left, text.top, std::max(width, 2.0 * kGutter), std::max(height, 2.0 * kGutter));

    // Then placed: from the right edge leftward, or the left rightward.
    std::vector<Cell> cells;
    double x = leftToRight ? text.left + kGutter : text.left + width - kGutter;
    for (const Column& column : columns)
    {
        if (!leftToRight)
            x -= column.width;
        for (Cell cell : column.cells)
        {
            cell.rect = QRectF(x, text.top + kGutter + cell.rect.top(), column.width, cell.rect.height());
            cells.push_back(cell);
        }
        // An empty column still holds the caret.
        if (column.cells.empty())
            cells.push_back(Cell{static_cast<int>(joined.length()), 0, QRectF(x, text.top + kGutter, column.width, 0.0)});
        if (leftToRight)
            x += column.width;
    }
    return cells;
}

const Line& lineFor(const Layout& layout, int index)
{
    // The last line that starts at or before the index; an index at the very
    // end of a wrapped line belongs to the line that follows it.
    size_t chosen = 0;
    for (size_t i = 0; i < layout.lines.size(); ++i)
    {
        if (layout.lines[i].start <= index)
            chosen = i;
    }
    return layout.lines[chosen];
}

double xOfIndex(const fla::StaticText& text, const Line& line, int index, const QString& joined)
{
    (void)text;
    double x = line.x;
    for (const Segment& segment : line.segments)
    {
        x = segment.x;
        if (index <= segment.start)
            return segment.x;
        const QFontMetricsF fm(fontFor(text.runs[segment.run]));
        if (index < segment.start + segment.length)
            return segment.x + fm.horizontalAdvance(joined.mid(segment.start, index - segment.start));
        x = segment.x + segment.width;
    }
    return x;
}

} // namespace

QHash<QString, QString> fontMapping()
{
    return mapping();
}

void setFontMapping(const QHash<QString, QString>& newMapping)
{
    mapping() = newMapping;
    faceCache().clear();
    QSettings settings;
    settings.remove("fontMapping");
    settings.beginGroup("fontMapping");
    for (auto it = newMapping.begin(); it != newMapping.end(); ++it)
        settings.setValue(QString(it.key()).replace("/", "%2F"), it.value());
    settings.endGroup();
}

void setFontSymbols(const QHash<QString, QString>& fonts)
{
    if (fonts == symbolFonts())
        return;
    symbolFonts() = fonts;
    faceCache().clear();
}

bool isInstalled(const QString& face)
{
    return resolveFace(face).installed;
}

QString familyOf(const QString& face)
{
    return resolveFace(face).family;
}

QString styleOf(const QString& face)
{
    const Face resolved = resolveFace(face);
    if (!resolved.styleName.isEmpty())
        return resolved.styleName;
    if (resolved.bold && resolved.italic)
        return "Bold Italic";
    if (resolved.bold)
        return "Bold";
    if (resolved.italic)
        return "Italic";
    return "Regular";
}

QString postScriptName(const QString& family, const QString& style)
{
    static QHash<QString, QString> cache;
    const QString key = family + '\n' + style;
    const auto cached = cache.find(key);
    if (cached != cache.end())
        return cached.value();
    QFont font(family);
    if (!style.isEmpty())
        font.setStyleName(style);
    const QString name = postScriptNameOf(font);
    cache.insert(key, name);
    return name;
}

QString faceName(const QString& family, const QString& style)
{
    const QString name = postScriptName(family, style);
    if (!name.isEmpty())
        return name;
    // A font that does not say: its family run together, as the common ones
    // are named, and the style after a dash.
    static const QHash<QString, QString> postScriptNames = {
        {"Arial", "ArialMT"}, {"Times New Roman", "TimesNewRomanPSMT"}, {"Courier New", "CourierNewPSMT"}};
    const QString base = QString(family).remove(' ');
    const QString styleWords = QString(style).remove(' ');
    if (styleWords.isEmpty() || styleWords.compare("Regular", Qt::CaseInsensitive) == 0 ||
        styleWords.compare("Normal", Qt::CaseInsensitive) == 0)
        return postScriptNames.value(family, base);
    return base + '-' + styleWords;
}

QFont fontFor(const fla::TextRun& run)
{
    const Face face = resolveFace(run.face.empty() ? QString("Arial") : QString::fromStdString(run.face));
    QFont font(face.family);
    // The face's own style, with the run's faux bold and italic on top.
    const bool fauxBold = keptAttribute(run, "bold") == "true" && !face.bold;
    const bool fauxItalic = keptAttribute(run, "italic") == "true" && !face.italic;
    if (!face.styleName.isEmpty() && !fauxBold && !fauxItalic)
        font.setStyleName(face.styleName);
    else
    {
        int weight = face.weight > 0 ? face.weight : face.bold ? 700 : 400;
        if (!face.styleName.isEmpty())
            weight = std::max(weight, weightOfStyle(face.styleName));
        if (fauxBold)
            weight = std::max(weight, 700);
        font.setWeight(static_cast<QFont::Weight>(weight));
        font.setItalic(face.italic || fauxItalic);
        if (face.narrow || face.styleName.contains("Narrow", Qt::CaseInsensitive))
            font.setStretch(QFont::Condensed);
    }
    font.setKerning(run.autoKern);
    if (run.letterSpacing != 0.0)
        font.setLetterSpacing(QFont::AbsoluteSpacing, run.letterSpacing);
    // The run's size is in pixels; a point size at the screen's dpi draws
    // exactly that many. Super- and subscripts are set smaller.
    double pixels = run.size > 0.0 ? run.size : 12.0;
    const std::string position = keptAttribute(run, "characterPosition");
    if (position == "superscript" || position == "subscript")
        pixels *= 0.6;
    font.setPointSizeF(pixels * 72.0 / logicalDpi());
    return font;
}

QString joinedText(const fla::StaticText& text)
{
    QString joined;
    for (const fla::TextRun& run : text.runs)
        joined += QString::fromStdString(run.text);
    return joined;
}

Layout layout(const fla::StaticText& text)
{
    return Builder(text).build();
}

QRectF localBounds(const fla::StaticText& text)
{
    if (isVertical(text))
    {
        QRectF bounds;
        verticalCells(text, &bounds);
        return bounds;
    }
    return layout(text).bounds;
}

namespace {
bool s_fieldOutlines = true;
} // namespace

void setFieldOutlines(bool on)
{
    s_fieldOutlines = on;
}

bool fieldOutlines()
{
    return s_fieldOutlines;
}

void draw(QPainter& painter, const fla::StaticText& text)
{
    if (isVertical(text))
    {
        QRectF bounds;
        const std::vector<Cell> cells = verticalCells(text, &bounds);
        const QString joined = joinedText(text);
        painter.setBrush(Qt::NoBrush);
        if (text.textType != fla::StaticText::TextType::Static && s_fieldOutlines)
        {
            QPen outline(QColor(0, 0, 0), 0.0);
            outline.setStyle(Qt::DotLine);
            painter.setPen(outline);
            painter.drawRect(bounds);
        }
        for (const Cell& cell : cells)
        {
            if (cell.index >= joined.length() || isBreak(joined[cell.index]) || text.runs.empty())
                continue;
            const fla::TextRun& run = text.runs[static_cast<size_t>(cell.run)];
            painter.setFont(fontFor(run));
            painter.setPen(QPen(colorOf(run), 1.0));
            painter.drawText(cell.rect, Qt::AlignCenter, QString(joined[cell.index]));
        }
        return;
    }
    const Layout laid = layout(text);
    const QString joined = joinedText(text);
    painter.setBrush(Qt::NoBrush);

    // A dynamic or input field shows its box on the stage as a dotted
    // outline, marking a field that is not plain artwork.
    if (text.textType != fla::StaticText::TextType::Static && s_fieldOutlines)
    {
        QPen outline(QColor(0, 0, 0), 0.0);
        outline.setStyle(Qt::DotLine);
        painter.setPen(outline);
        painter.drawRect(laid.bounds);
    }
    for (const Line& line : laid.lines)
    {
        for (const Segment& segment : line.segments)
        {
            const fla::TextRun& run = text.runs[segment.run];
            QFont font = fontFor(run);
            if (line.wordSpacing > 0.0)
                font.setWordSpacing(line.wordSpacing);
            painter.setFont(font);
            painter.setPen(QPen(colorOf(run), 1.0));
            painter.drawText(QPointF(segment.x, line.top + line.ascent + baselineShift(run)),
                joined.mid(segment.start, segment.length));
        }
    }
}

std::vector<fla::textanim::Letter> letters(const fla::StaticText& text)
{
    const QString joined = joinedText(text);
    std::vector<fla::textanim::Letter> list(static_cast<size_t>(joined.length()));
    // Which line each character is on, from the layout the stage draws.
    std::vector<int> lineOf(static_cast<size_t>(joined.length()), 0);
    int lines = 1;
    if (isVertical(text))
    {
        // Each letter's middle is its cell's, and each column a line.
        int column = 0;
        double columnX = 0.0;
        bool first = true;
        for (const Cell& cell : verticalCells(text, nullptr))
        {
            if (cell.index < 0 || cell.index >= joined.length())
                continue;
            if (!first && std::fabs(cell.rect.left() - columnX) > 1.0e-6)
                ++column;
            first = false;
            columnX = cell.rect.left();
            fla::textanim::Letter& letter = list[static_cast<size_t>(cell.index)];
            letter.middleX = cell.rect.center().x();
            letter.middleY = cell.rect.center().y();
            letter.vertical = true;
            lineOf[static_cast<size_t>(cell.index)] = column;
        }
        lines = column + 1;
    }
    else
    {
        const Layout laid = layout(text);
        lines = std::max(1, static_cast<int>(laid.lines.size()));
        for (size_t l = 0; l < laid.lines.size(); ++l)
        {
            const Line& line = laid.lines[l];
            for (int i = line.start; i < line.start + line.length + 1 && i < joined.length(); ++i)
                if (i >= 0)
                    lineOf[static_cast<size_t>(i)] = static_cast<int>(l);
            // Each letter's middle, as drawAnimated finds it.
            for (const Segment& segment : line.segments)
            {
                const fla::TextRun& run = text.runs[static_cast<size_t>(segment.run)];
                QFont font = fontFor(run);
                if (line.wordSpacing > 0.0)
                    font.setWordSpacing(line.wordSpacing);
                const QFontMetricsF metrics(font);
                const QString part = joined.mid(segment.start, segment.length);
                for (int k = 0; k < part.length(); ++k)
                {
                    const int index = segment.start + k;
                    if (index < 0 || index >= joined.length())
                        continue;
                    const double x = segment.x + metrics.horizontalAdvance(part.left(k));
                    const double width = metrics.horizontalAdvance(part.mid(k, 1));
                    list[static_cast<size_t>(index)].middleX = x + width / 2.0;
                    list[static_cast<size_t>(index)].middleY = line.top + line.height / 2.0;
                }
            }
        }
    }
    int word = -1;
    bool inWord = false;
    for (int i = 0; i < joined.length(); ++i)
    {
        const bool space = joined[i].isSpace();
        if (!space && !inWord)
            ++word;
        inWord = !space;
        fla::textanim::Letter& letter = list[static_cast<size_t>(i)];
        letter.index = i;
        letter.word = std::max(0, word);
        letter.line = lineOf[static_cast<size_t>(i)];
        letter.character = joined[i].unicode();
    }
    for (fla::textanim::Letter& letter : list)
    {
        letter.count = static_cast<int>(list.size());
        letter.words = std::max(1, word + 1);
        letter.lines = lines;
    }
    return list;
}

/// \a letter drawn at \a at blurred by \a radius (in the painter's units):
/// drawn into an image at the painter's scale, blurred, then drawn back.
void drawBlurredLetter(QPainter& painter, const QFont& font, const QColor& ink, const QPointF& at, const QString& letter,
    double radius)
{
    const QFontMetricsF metrics(font);
    const QRectF box = metrics.boundingRect(letter).translated(at).adjusted(-radius * 2.0, -radius * 2.0, radius * 2.0,
        radius * 2.0);
    const QTransform toDevice = painter.worldTransform();
    const double scale = std::max(0.05, std::sqrt(std::fabs(toDevice.determinant())));
    const QSize size(std::clamp(static_cast<int>(std::ceil(box.width() * scale)), 1, 4096),
        std::clamp(static_cast<int>(std::ceil(box.height() * scale)), 1, 4096));
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    {
        QPainter letterPainter(&image);
        letterPainter.setRenderHints(painter.renderHints());
        letterPainter.scale(scale, scale);
        letterPainter.translate(-box.topLeft());
        letterPainter.setFont(font);
        letterPainter.setPen(QPen(ink, 1.0));
        letterPainter.drawText(at, letter);
    }
    fla::boxBlur(reinterpret_cast<uint32_t*>(image.bits()), image.width(), image.height(), radius * scale * 2.0,
        radius * scale * 2.0, 3);
    painter.drawImage(box, image);
}

/// One letter as \a change leaves it: moved, turned and scaled about
/// \a middle, faded, tinted, blurred or swapped, its baseline starting at
/// \a at.
void drawChangedLetter(QPainter& painter, const QFont& font, QColor ink, const QPointF& middle, const QPointF& at,
    const QString& letter, const fla::textanim::Change& change, double opacity)
{
    painter.save();
    painter.translate(middle.x() + change.x, middle.y() + change.y);
    painter.rotate(change.rotation);
    // Turned in depth, seen in perspective from in front.
    if (change.turnX != 0.0 || change.turnY != 0.0)
    {
        QTransform depth;
        depth.rotate(change.turnX, Qt::XAxis, 1024.0);
        depth.rotate(change.turnY, Qt::YAxis, 1024.0);
        painter.setTransform(depth, true);
    }
    painter.scale(change.scale, change.scale);
    painter.translate(-middle);
    painter.setOpacity(opacity * std::min(1.0, change.alpha));
    const QString shown = change.character ? QString(QChar(static_cast<char16_t>(change.character))) : letter;
    if (change.tint > 0.0)
    {
        const double u = std::min(1.0, change.tint);
        const QColor to(static_cast<int>((change.tintColor >> 16) & 0xFF), static_cast<int>((change.tintColor >> 8) & 0xFF),
            static_cast<int>(change.tintColor & 0xFF));
        ink = QColor::fromRgbF(ink.redF() + (to.redF() - ink.redF()) * u, ink.greenF() + (to.greenF() - ink.greenF()) * u,
            ink.blueF() + (to.blueF() - ink.blueF()) * u, ink.alphaF());
    }
    painter.setFont(font);
    painter.setPen(QPen(ink, 1.0));
    if (change.blur > 0.05)
        drawBlurredLetter(painter, font, ink, at, shown, change.blur);
    else
        painter.drawText(at, shown);
    painter.restore();
}

/// Vertical text with its letters changed: each about the middle of the
/// cell it stands in, upright in its column as draw() sets it.
void drawAnimatedVertical(QPainter& painter, const fla::StaticText& text, const std::vector<fla::textanim::Change>& changes)
{
    QRectF bounds;
    const std::vector<Cell> cells = verticalCells(text, &bounds);
    const QString joined = joinedText(text);
    painter.setBrush(Qt::NoBrush);
    if (text.textType != fla::StaticText::TextType::Static && s_fieldOutlines)
    {
        QPen outline(QColor(0, 0, 0), 0.0);
        outline.setStyle(Qt::DotLine);
        painter.setPen(outline);
        painter.drawRect(bounds);
    }
    const double opacity = painter.opacity();
    for (const Cell& cell : cells)
    {
        if (cell.index >= joined.length() || isBreak(joined[cell.index]) || text.runs.empty() || joined[cell.index].isSpace())
            continue;
        const fla::textanim::Change change = cell.index < static_cast<int>(changes.size())
            ? changes[static_cast<size_t>(cell.index)] : fla::textanim::Change();
        if (change.alpha <= 0.0 || change.scale == 0.0)
            continue;
        const fla::TextRun& run = text.runs[static_cast<size_t>(cell.run)];
        const QFont font = fontFor(run);
        const QFontMetricsF metrics(font);
        const QString letter(joined[cell.index]);
        // Centered across the column, its line as tall as the cell, as
        // draw() aligns it.
        const QPointF middle = cell.rect.center();
        const QPointF at(middle.x() - metrics.horizontalAdvance(letter) / 2.0,
            cell.rect.top() + (cell.rect.height() - metrics.height()) / 2.0 + metrics.ascent());
        drawChangedLetter(painter, font, colorOf(run), middle, at, letter, change, opacity);
    }
}

void drawAnimated(QPainter& painter, const fla::StaticText& text, const std::vector<fla::textanim::Change>& changes)
{
    if (isVertical(text))
    {
        drawAnimatedVertical(painter, text, changes);
        return;
    }
    const Layout laid = layout(text);
    const QString joined = joinedText(text);
    painter.setBrush(Qt::NoBrush);
    if (text.textType != fla::StaticText::TextType::Static && s_fieldOutlines)
    {
        QPen outline(QColor(0, 0, 0), 0.0);
        outline.setStyle(Qt::DotLine);
        painter.setPen(outline);
        painter.drawRect(laid.bounds);
    }
    const double opacity = painter.opacity();
    for (const Line& line : laid.lines)
    {
        for (const Segment& segment : line.segments)
        {
            const fla::TextRun& run = text.runs[static_cast<size_t>(segment.run)];
            QFont font = fontFor(run);
            if (line.wordSpacing > 0.0)
                font.setWordSpacing(line.wordSpacing);
            const QFontMetricsF metrics(font);
            const QString part = joined.mid(segment.start, segment.length);
            const double baseline = line.top + line.ascent + baselineShift(run);
            painter.setFont(font);
            painter.setPen(QPen(colorOf(run), 1.0));
            // Each letter on its own, where the whole run would put it.
            for (int k = 0; k < part.length(); ++k)
            {
                const int index = segment.start + k;
                const fla::textanim::Change change = index < static_cast<int>(changes.size())
                    ? changes[static_cast<size_t>(index)] : fla::textanim::Change();
                if (change.alpha <= 0.0 || change.scale == 0.0 || part[k].isSpace())
                    continue;
                const double x = segment.x + metrics.horizontalAdvance(part.left(k));
                const double width = metrics.horizontalAdvance(part.mid(k, 1));
                const QPointF middle(x + width / 2.0, line.top + line.height / 2.0);
                drawChangedLetter(painter, font, colorOf(run), middle, QPointF(x, baseline), part.mid(k, 1), change, opacity);
            }
        }
    }
}

std::vector<QPolygonF> animatedBoxes(const fla::StaticText& text, const std::vector<fla::textanim::Change>& changes)
{
    std::vector<QPolygonF> boxes;
    const QString joined = joinedText(text);
    // A letter's box as drawChangedLetter places it.
    const auto add = [&](int index, const QRectF& box, const QPointF& middle) {
        if (index < 0 || index >= joined.length() || isBreak(joined[index]) || box.isEmpty())
            return;
        const fla::textanim::Change change =
            index < static_cast<int>(changes.size()) ? changes[static_cast<size_t>(index)] : fla::textanim::Change();
        if (change.alpha < 0.05 || change.scale == 0.0)
            return;
        QTransform placed;
        placed.translate(middle.x() + change.x, middle.y() + change.y);
        placed.rotate(change.rotation);
        if (change.turnX != 0.0 || change.turnY != 0.0)
        {
            QTransform depth;
            depth.rotate(change.turnX, Qt::XAxis, 1024.0);
            depth.rotate(change.turnY, Qt::YAxis, 1024.0);
            placed = depth * placed;
        }
        placed.scale(change.scale, change.scale);
        placed.translate(-middle.x(), -middle.y());
        boxes.push_back(placed.map(QPolygonF(box)));
    };
    if (isVertical(text))
    {
        for (const Cell& cell : verticalCells(text, nullptr))
            add(cell.index, cell.rect, cell.rect.center());
        return boxes;
    }
    const Layout laid = layout(text);
    for (const Line& line : laid.lines)
    {
        for (const Segment& segment : line.segments)
        {
            const fla::TextRun& run = text.runs[static_cast<size_t>(segment.run)];
            QFont font = fontFor(run);
            if (line.wordSpacing > 0.0)
                font.setWordSpacing(line.wordSpacing);
            const QFontMetricsF metrics(font);
            const QString part = joined.mid(segment.start, segment.length);
            for (int k = 0; k < part.length(); ++k)
            {
                const double x = segment.x + metrics.horizontalAdvance(part.left(k));
                const double width = metrics.horizontalAdvance(part.mid(k, 1));
                add(segment.start + k, QRectF(x, line.top, width, line.height),
                    QPointF(x + width / 2.0, line.top + line.height / 2.0));
            }
        }
    }
    return boxes;
}

int indexAt(const fla::StaticText& text, const QPointF& localPos)
{
    if (isVertical(text))
    {
        // The nearest cell edge: above a cell's middle is before it.
        const std::vector<Cell> cells = verticalCells(text, nullptr);
        int best = 0;
        double bestDistance = 1.0e300;
        for (const Cell& cell : cells)
        {
            const double dx = localPos.x() < cell.rect.left() ? cell.rect.left() - localPos.x()
                : localPos.x() > cell.rect.right()            ? localPos.x() - cell.rect.right()
                                                              : 0.0;
            for (int end = 0; end < 2; ++end)
            {
                const double y = end == 0 ? cell.rect.top() : cell.rect.bottom();
                const double distance = dx * 4.0 + std::abs(localPos.y() - y);
                if (distance < bestDistance)
                {
                    bestDistance = distance;
                    best = cell.index + (end == 1 && cell.rect.height() > 0.0 ? 1 : 0);
                }
            }
        }
        return best;
    }
    const Layout laid = layout(text);
    if (laid.lines.empty())
        return 0;
    const QString joined = joinedText(text);

    const Line* line = &laid.lines.front();
    for (const Line& candidate : laid.lines)
    {
        if (localPos.y() >= candidate.top)
            line = &candidate;
    }

    int best = line->start;
    double bestDistance = std::abs(localPos.x() - line->x);
    for (const Segment& segment : line->segments)
    {
        const QFontMetricsF fm(fontFor(text.runs[segment.run]));
        for (int k = 0; k <= segment.length; ++k)
        {
            const double x = segment.x + fm.horizontalAdvance(joined.mid(segment.start, k));
            const double distance = std::abs(localPos.x() - x);
            if (distance < bestDistance)
            {
                bestDistance = distance;
                best = segment.start + k;
            }
        }
    }
    return best;
}

std::vector<QRectF> selectionRects(const fla::StaticText& text, int from, int to)
{
    std::vector<QRectF> bands;
    if (to <= from)
        return bands;
    if (isVertical(text))
    {
        for (const Cell& cell : verticalCells(text, nullptr))
            if (cell.index >= from && cell.index < to)
                bands.push_back(cell.rect.height() > 0.0 ? cell.rect : cell.rect.adjusted(0.0, 0.0, 0.0, 3.0));
        return bands;
    }
    const Layout laid = layout(text);
    const QString joined = joinedText(text);
    for (const Line& line : laid.lines)
    {
        const int lineEnd = line.start + line.length;
        const int a = std::max(from, line.start);
        const int b = std::min(to, lineEnd);
        if (b <= a && !(from <= line.start && to > lineEnd))
            continue;
        const double x1 = xOfIndex(text, line, std::max(a, line.start), joined);
        double x2 = xOfIndex(text, line, std::max(b, line.start), joined);
        // A line break inside the range shows as a sliver past the line's end.
        if (to > lineEnd && from <= lineEnd)
            x2 = std::max(x2, x1 + 3.0);
        bands.push_back(QRectF(x1, line.top, x2 - x1, line.height));
    }
    return bands;
}

QRectF caretRect(const fla::StaticText& text, int index)
{
    if (isVertical(text))
    {
        // Across the column, at the top of the cell it comes before, or at
        // the foot of the last.
        const std::vector<Cell> cells = verticalCells(text, nullptr);
        if (cells.empty())
            return QRectF(text.left + kGutter, text.top + kGutter, 12.0, 0.0);
        for (const Cell& cell : cells)
            if (cell.index == index)
                return QRectF(cell.rect.left(), cell.rect.top(), cell.rect.width(), 0.0);
        const Cell& last = cells.back();
        return QRectF(last.rect.left(), last.rect.bottom(), last.rect.width(), 0.0);
    }
    const Layout laid = layout(text);
    if (laid.lines.empty())
        return QRectF(text.left + kGutter, text.top + kGutter, 0.0, 12.0);
    const QString joined = joinedText(text);
    const Line& line = lineFor(laid, index);
    const double x = xOfIndex(text, line, index, joined);
    return QRectF(x, line.top, 0.0, line.height);
}

} // namespace TextLayout
