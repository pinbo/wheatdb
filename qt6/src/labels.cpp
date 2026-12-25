#include "labels.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

#include <cmath>
#include <limits>

using namespace Qt::StringLiterals;

namespace {

LabelDesign size(const QString &name, bool metric, double width, double height)
{
    LabelDesign d;
    d.sizeName = name;
    d.metric = metric;
    d.width = width;
    d.height = height;
    d.sheet = false;
    return d;
}

LabelDesign sheet(LabelDesign d, double pageWidth, double pageHeight, int columns, int rows, double top, double left,
                  double gapX, double gapY)
{
    d.sheet = true;
    d.pageWidth = pageWidth;
    d.pageHeight = pageHeight;
    d.columns = columns;
    d.rows = rows;
    d.marginTop = top;
    d.marginLeft = left;
    d.gapX = gapX;
    d.gapY = gapY;
    return d;
}

QString quoted(QString s)
{
    s.replace(u'\\', "\\\\"_L1).replace(u'"', "\\\""_L1).replace(u'\n', u' ');
    return u'"' + s + u'"';
}

QByteArray content(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

void writeFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.flush())
        throw Error(u"Cannot write %1: %2"_s.arg(path, file.errorString()));
}

const QRegularExpression &fieldPattern()
{
    static const QRegularExpression pattern(uR"(\{([^{}]+)\})"_s);
    return pattern;
}

} // namespace

LabelDesign LabelDesign::standard()
{
    LabelDesign d = labelSizes().first();
    d.lines = {{u"{designation}"_s, 11, true},
               {u"{trial_code}"_s, 7},
               {u"Entry {entry_number} | Rep {rep} | Block {block}"_s, 8},
               {u"Range {range_row} | Pass {pass_col}"_s, 8},
               {u"{plot_barcode}"_s, 7}};
    return d;
}

const QList<LabelDesign> &labelSizes()
{
    static const QList<LabelDesign> sizes{
        sheet(size(u"Avery 5160: 2 5/8 x 1 in, 30 per sheet"_s, false, 2.625, 1), 8.5, 11, 3, 10, 0.5, 0.1875, 0.125, 0),
        sheet(size(u"Avery 5161: 4 x 1 in, 20 per sheet"_s, false, 4, 1), 8.5, 11, 2, 10, 0.5, 0.15625, 0.1875, 0),
        sheet(size(u"Avery 5163: 4 x 2 in, 10 per sheet"_s, false, 4, 2), 8.5, 11, 2, 5, 0.5, 0.15625, 0.1875, 0),
        sheet(size(u"Avery 5167: 1 3/4 x 1/2 in, 80 per sheet"_s, false, 1.75, 0.5), 8.5, 11, 4, 20, 0.5, 0.3, 0.3, 0),
        sheet(size(u"Avery L7160: 63.5 x 38.1 mm, 21 per A4 sheet"_s, true, 63.5, 38.1), 210, 297, 3, 7, 15.1, 7.2, 2.5, 0),
        size(u"Roll 2 x 1 in"_s, false, 2, 1),
        size(u"Roll 2 1/4 x 1 1/4 in"_s, false, 2.25, 1.25),
        size(u"Roll 3 x 1 in"_s, false, 3, 1),
        size(u"Roll 3 x 2 in"_s, false, 3, 2),
        size(u"Roll 4 x 2 in"_s, false, 4, 2),
        size(u"Roll 4 x 6 in"_s, false, 4, 6),
        size(u"Roll 50 x 25 mm"_s, true, 50, 25),
    };
    return sizes;
}

void LabelDesign::setMetric(bool on)
{
    if (on == metric)
        return;
    metric = on;
    for (double *length : {&width, &height, &pageWidth, &pageHeight, &marginTop, &marginLeft, &gapX, &gapY, &insetTop,
                           &insetBottom, &insetLeft, &insetRight, &qrSize, &barHeight, &barWidth,
                           &qrPlace.moveRight, &qrPlace.moveDown, &barPlace.moveRight, &barPlace.moveDown,
                           &textPlace.moveRight, &textPlace.moveDown, &textWidth})
        *length = on ? *length * 25.4 : *length / 25.4;
}

void LabelDesign::check() const
{
    const double tolerance = metric ? 0.3 : 0.012;
    if (width <= 0 || height <= 0)
        throw Error(u"The label needs a width and a height."_s);
    if (sheet) {
        const double usedWidth = marginLeft + columns * width + (columns - 1) * gapX;
        const double usedHeight = marginTop + rows * height + (rows - 1) * gapY;
        if (usedWidth > pageWidth + tolerance)
            throw Error(u"%1 labels across need a page %2 wide, but it is %3."_s
                            .arg(columns).arg(usedWidth, 0, 'f', 2).arg(pageWidth, 0, 'f', 2));
        if (usedHeight > pageHeight + tolerance)
            throw Error(u"%1 labels down need a page %2 high, but it is %3."_s
                            .arg(rows).arg(usedHeight, 0, 'f', 2).arg(pageHeight, 0, 'f', 2));
    }
    const double across = innerWidth(), down = innerHeight();
    if (across <= 0 || down <= 0 || (bars && barHeight > down + tolerance))
        throw Error(u"The label margins and the barcode leave no room."_s);
    if (bars && barWidth > across + tolerance)
        throw Error(u"The Code 128 bars are wider than the space between the margins (%1)."_s.arg(across, 0, 'f', 2));
    if (qr && (qrSize > down + tolerance || qrSize > across + tolerance))
        throw Error(u"The QR code is larger than the space left on the label (%1 wide, %2 high)."_s
                        .arg(across, 0, 'f', 2).arg(down, 0, 'f', 2));
    const LabelLayout places = layout();
    const QRectF inside = QRectF(insetLeft, insetTop, across, down).adjusted(-tolerance, -tolerance, tolerance, tolerance);
    if (qr && !inside.contains(places.qr))
        throw Error(u"The QR code is moved outside the label margins."_s);
    if (bars && !inside.contains(places.bars))
        throw Error(u"The Code 128 bars are moved outside the label margins."_s);
    const QRectF both = places.qr & places.bars;
    if (qr && bars && both.width() > tolerance && both.height() > tolerance)
        throw Error(u"The QR code and the Code 128 bars overlap. Move one of them or make it smaller."_s);
}

LabelLayout LabelDesign::layout() const
{
    const QRectF inside(insetLeft, insetTop, innerWidth(), innerHeight());
    const double gap = 3.0 / 72 * (metric ? 25.4 : 1);
    const auto placed = [](const QRectF &space, QSizeF size, const LabelPlace &place) {
        return QRectF(QPointF(space.left() + (space.width() - size.width()) * place.across / 2,
                              space.top() + (space.height() - size.height()) * place.down / 2), size);
    };

    LabelLayout l;
    if (bars) {
        l.bars = placed(inside, {barWidth > 0 ? barWidth : inside.width(), barHeight}, barPlace);
        l.bars.translate(barPlace.moveRight, barPlace.moveDown);
    }
    if (qr) {
        const QSizeF size(qrSize, qrSize);
        l.qr = placed(inside, size, qrPlace);
        if (bars && l.qr.intersects(l.bars)) { // then it goes above or below the bars, where there is more space
            QRectF space = inside;
            if (l.bars.top() - inside.top() >= inside.bottom() - l.bars.bottom())
                space.setBottom(std::max(inside.top() + qrSize, l.bars.top() - gap));
            else
                space.setTop(std::min(inside.bottom() - qrSize, l.bars.bottom() + gap));
            l.qr = placed(space, size, qrPlace);
        }
        l.qr.translate(qrPlace.moveRight, qrPlace.moveDown);
    }

    // The text gets the largest space on one side of each code. Above or below the bars and beside the QR code
    // is preferred, unless another place is much larger.
    const auto sides = [gap](const QRectF &space, const QRectF &code) {
        if (code.isNull())
            return QList<QRectF>{space};
        QList<QRectF> list{space, space, space, space};
        list[0].setBottom(std::min(space.bottom(), code.top() - gap));
        list[1].setTop(std::max(space.top(), code.bottom() + gap));
        list[2].setRight(std::min(space.right(), code.left() - gap));
        list[3].setLeft(std::max(space.left(), code.right() + gap));
        return list;
    };
    struct Space {
        QRectF area;
        double score;
    };
    QList<Space> spaces;
    const QList<QRectF> besideBars = sides(inside, l.bars);
    for (qsizetype i = 0; i < besideBars.size(); ++i) {
        const QList<QRectF> besideBoth = sides(besideBars[i], l.qr);
        for (qsizetype k = 0; k < besideBoth.size(); ++k) {
            const QRectF &area = besideBoth[k];
            if (area.width() <= 0 || area.height() <= 0)
                continue;
            const bool usual = (besideBars.size() == 1 || i < 2) && (besideBoth.size() == 1 || k >= 2);
            spaces << Space{area, area.width() * area.height() * (usual ? 1.4 : 1)};
        }
    }
    if (spaces.isEmpty())
        return l;
    // Stable, so that the first of equal spaces is used.
    std::stable_sort(spaces.begin(), spaces.end(), [](const Space &a, const Space &b) { return a.score > b.score; });
    if (textAuto) {
        l.text = spaces.first().area;
        if (textWidth > 0)
            l.text.setWidth(std::min(l.text.width(), textWidth));
        return l;
    }

    // At a chosen place, the text gets the nearest space that is not too small for it.
    double points = 0;
    for (const LabelLine &line : lines)
        points += line.size;
    const double height = points * 0.7 / 72 * (metric ? 25.4 : 1);
    const auto roomy = [&](const Space &s) {
        return s.area.height() >= height && s.area.width() >= inside.width() * 0.3;
    };
    if (std::any_of(spaces.cbegin(), spaces.cend(), roomy))
        spaces.removeIf([&](const Space &s) { return !roomy(s); });
    const auto within = [](const QRectF &r, const QPointF &p) {
        return QPointF(std::clamp(p.x(), r.left(), r.right()), std::clamp(p.y(), r.top(), r.bottom()));
    };
    const auto goTo = [&](const QPointF &wanted) {
        double nearest = std::numeric_limits<double>::max();
        for (const Space &s : std::as_const(spaces)) {
            const QPointF point = within(s.area, wanted);
            const double distance = std::hypot(point.x() - wanted.x(), point.y() - wanted.y());
            if (distance < nearest - 1e-9) {
                nearest = distance;
                l.text = s.area;
                l.textAnchor = point;
            }
        }
    };
    goTo(placed(inside, {0, 0}, textPlace).topLeft());
    goTo(l.textAnchor + QPointF(textPlace.moveRight, textPlace.moveDown));
    return l;
}

QJsonObject LabelDesign::toJson() const
{
    const auto place = [](const LabelPlace &p) {
        return QJsonObject{{u"across"_s, p.across}, {u"down"_s, p.down}, {u"moveRight"_s, p.moveRight},
                           {u"moveDown"_s, p.moveDown}};
    };
    QJsonArray texts;
    for (const LabelLine &l : lines) {
        texts << QJsonObject{{u"text"_s, l.text}, {u"size"_s, l.size}, {u"bold"_s, l.bold}, {u"align"_s, l.align}};
    }
    return {{u"sizeName"_s, sizeName}, {u"metric"_s, metric}, {u"width"_s, width}, {u"height"_s, height},
            {u"sheet"_s, sheet}, {u"pageWidth"_s, pageWidth}, {u"pageHeight"_s, pageHeight},
            {u"marginTop"_s, marginTop}, {u"marginLeft"_s, marginLeft}, {u"gapX"_s, gapX}, {u"gapY"_s, gapY},
            {u"columns"_s, columns}, {u"rows"_s, rows}, {u"insetTop"_s, insetTop}, {u"insetBottom"_s, insetBottom},
            {u"insetLeft"_s, insetLeft}, {u"insetRight"_s, insetRight}, {u"outline"_s, outline},
            {u"qr"_s, qr}, {u"qrSize"_s, qrSize}, {u"bars"_s, bars}, {u"barHeight"_s, barHeight},
            {u"barWidth"_s, barWidth}, {u"qrPlace"_s, place(qrPlace)}, {u"barPlace"_s, place(barPlace)},
            {u"textAuto"_s, textAuto}, {u"textPlace"_s, place(textPlace)}, {u"textWidth"_s, textWidth},
            {u"codeField"_s, codeField}, {u"lines"_s, texts}};
}

LabelDesign LabelDesign::fromJson(const QJsonObject &o)
{
    LabelDesign d;
    d.sizeName = o[u"sizeName"_s].toString();
    d.metric = o[u"metric"_s].toBool();
    d.width = o[u"width"_s].toDouble(d.width);
    d.height = o[u"height"_s].toDouble(d.height);
    d.sheet = o[u"sheet"_s].toBool(d.sheet);
    d.pageWidth = o[u"pageWidth"_s].toDouble(d.pageWidth);
    d.pageHeight = o[u"pageHeight"_s].toDouble(d.pageHeight);
    d.marginTop = o[u"marginTop"_s].toDouble(d.marginTop);
    d.marginLeft = o[u"marginLeft"_s].toDouble(d.marginLeft);
    d.gapX = o[u"gapX"_s].toDouble(d.gapX);
    d.gapY = o[u"gapY"_s].toDouble(d.gapY);
    d.columns = std::max(1, o[u"columns"_s].toInt(d.columns));
    d.rows = std::max(1, o[u"rows"_s].toInt(d.rows));
    const double padding = o[u"padding"_s].toDouble(d.insetTop); // designs saved before 2.4.1 have one margin
    d.insetTop = o[u"insetTop"_s].toDouble(padding);
    d.insetBottom = o[u"insetBottom"_s].toDouble(padding);
    d.insetLeft = o[u"insetLeft"_s].toDouble(padding);
    d.insetRight = o[u"insetRight"_s].toDouble(padding);
    d.outline = o[u"outline"_s].toBool();
    d.qr = o[u"qr"_s].toBool(d.qr);
    d.qrSize = o[u"qrSize"_s].toDouble(d.qrSize);
    d.bars = o[u"bars"_s].toBool(d.bars);
    d.barHeight = o[u"barHeight"_s].toDouble(d.barHeight);
    d.barWidth = o[u"barWidth"_s].toDouble(d.barWidth);
    const auto place = [&o](const QString &name, LabelPlace &p) {
        const QJsonObject saved = o[name].toObject();
        p.across = std::clamp(saved[u"across"_s].toInt(p.across), 0, 2);
        p.down = std::clamp(saved[u"down"_s].toInt(p.down), 0, 2);
        p.moveRight = saved[u"moveRight"_s].toDouble();
        p.moveDown = saved[u"moveDown"_s].toDouble();
    };
    place(u"qrPlace"_s, d.qrPlace);
    place(u"barPlace"_s, d.barPlace);
    place(u"textPlace"_s, d.textPlace);
    d.textAuto = o[u"textAuto"_s].toBool(d.textAuto);
    d.textWidth = o[u"textWidth"_s].toDouble(d.textWidth);
    d.codeField = o[u"codeField"_s].toString(d.codeField);
    for (const QJsonValue &v : o[u"lines"_s].toArray()) {
        const QString align = v[u"align"_s].toString();
        d.lines << LabelLine{v[u"text"_s].toString(), v[u"size"_s].toDouble(8), v[u"bold"_s].toBool(),
                             align == "center"_L1 || align == "right"_L1 ? align : u"left"_s};
    }
    return d;
}

QStringList unknownFields(const LabelDesign &design, const QStringList &fields)
{
    QStringList unknown;
    for (const LabelLine &line : design.lines) {
        for (const QRegularExpressionMatch &match : fieldPattern().globalMatch(line.text)) {
            if (!fields.contains(match.captured(1)) && !unknown.contains(match.captured(1)))
                unknown << match.captured(1);
        }
    }
    return unknown;
}

double thinnestBar(const LabelDesign &design, const QString &code)
{
    // Characters take 11 modules, but digits go two to a character in runs of at least four.
    // Start and check character take 11 modules each and the stop character 13.
    static const QRegularExpression digits(u"[0-9]{4,}"_s);
    qsizetype characters = code.size();
    for (const QRegularExpressionMatch &run : digits.globalMatch(code)) {
        const bool atStart = run.capturedStart() == 0, atEnd = run.capturedEnd() == code.size();
        const qsizetype switches = (atStart ? 0 : 1) + (atEnd ? 0 : 1);
        characters -= std::max<qsizetype>(0, run.capturedLength() / 2 - switches);
    }
    const double width = design.barWidth > 0 ? design.barWidth : design.innerWidth();
    return width * (design.metric ? 1 : 25.4) / (11 * characters + 35);
}

QString labelScript(const LabelDesign &d, const QString &title, const QString &dataFile, int copies, int skip)
{
    const QString unit = d.metric ? u"mm"_s : u"in"_s;
    const auto length = [&](double v) { return QString::number(std::abs(v) < 1e-9 ? 0 : v, 'g', 6) + unit; };
    const LabelLayout places = d.layout();
    const auto yes = [](bool b) { return b ? u"true"_s : u"false"_s; };

    QString s;
    QTextStream out(&s);
    out << "// Labels for " << QString(title).replace(u'\n', u' ') << ", made by WheatDB.\n"
        << "// Change the settings below or the data file, then make the PDF again with:\n"
        << "//   typst compile " << quoted(QFileInfo(dataFile).completeBaseName().remove("_data"_L1) + u".typ"_s) << "\n"
        << "#import \"@preview/tiaoma:0.4.0\": barcode, qrcode\n\n"
        << "// ---- Settings ----\n\n"
        << "#let data-file = " << quoted(dataFile) << "\n"
        << "#let copies = " << copies << " // of each label\n"
        << "#let skip = " << skip << " // positions already used on the first sheet\n\n"
        << "#let label-width = " << length(d.width) << "\n"
        << "#let label-height = " << length(d.height) << "\n"
        << "// Between the edges of the label and its content:\n"
        << "#let inset-top = " << length(d.insetTop) << "\n"
        << "#let inset-bottom = " << length(d.insetBottom) << "\n"
        << "#let inset-left = " << length(d.insetLeft) << "\n"
        << "#let inset-right = " << length(d.insetRight) << "\n"
        << "#let outline-labels = " << yes(d.outline) << "\n"
        << "#let font = \"Arial\"\n\n";
    const bool sheet = d.sheet;
    out << "#let page-width = " << (sheet ? length(d.pageWidth) : u"label-width"_s) << "\n"
        << "#let page-height = " << (sheet ? length(d.pageHeight) : u"label-height"_s) << "\n"
        << "#let across = " << (sheet ? d.columns : 1) << " // labels on a page\n"
        << "#let down = " << (sheet ? d.rows : 1) << "\n"
        << "#let margin-left = " << length(sheet ? d.marginLeft : 0) << "\n"
        << "#let margin-top = " << length(sheet ? d.marginTop : 0) << "\n"
        << "#let gap-x = " << length(sheet ? d.gapX : 0) << " // between labels\n"
        << "#let gap-y = " << length(sheet ? d.gapY : 0) << "\n\n"
        << "// Names in braces are columns of the data file. Parts separated by \" | \" are left out when\n"
        << "// their columns are blank. Text that is too long is made smaller.\n"
        << "#let lines = (\n";
    for (const LabelLine &l : d.lines) {
        out << "  (text: " << quoted(l.text) << ", size: " << l.size << "pt, bold: " << yes(l.bold)
            << ", align: " << l.align << "),\n";
    }
    out << ")\n\n"
        << "#let code-column = " << quoted(d.codeField) << " // what the codes contain\n"
        << "#let show-qr = " << yes(d.qr) << "\n"
        << "#let qr-size = " << length(d.qrSize) << "\n"
        << "#let show-bars = " << yes(d.bars) << " // Code 128\n"
        << "#let bar-height = " << length(d.barHeight) << "\n"
        << "#let bar-width = " << (d.barWidth > 0 ? length(d.barWidth) : u"label-width - inset-left - inset-right"_s)
        << "\n\n"
        << "// Positions, from the top left corner of the label\n"
        << "#let qr-x = " << length(places.qr.x()) << "\n"
        << "#let qr-y = " << length(places.qr.y()) << "\n"
        << "#let bar-x = " << length(places.bars.x()) << "\n"
        << "#let bar-y = " << length(places.bars.y()) << "\n"
        << "#let text-x = " << length(places.text.x()) << "\n"
        << "#let text-y = " << length(places.text.y()) << "\n"
        << "#let text-width = " << length(places.text.width()) << "\n"
        << "#let text-height = " << length(places.text.height()) << "\n";
    if (d.textAuto) {
        out << "#let text-place = none // or, to put the text somewhere in that space, for example its right end at\n"
            << "// x and its middle at y: (x: 1in, y: 0.5in, across: 100%, down: 50%, width: auto)\n";
    } else {
        out << "// The text is moved in that space until this much of its width and height is left of x and above y.\n"
            << "#let text-place = (x: " << length(places.textAnchor.x()) << ", y: " << length(places.textAnchor.y())
            << ", across: " << d.textPlace.across * 50 << "%, down: " << d.textPlace.down * 50 << "%, width: "
            << (d.textWidth > 0 ? length(d.textWidth) : u"auto"_s) << ")\n";
    }
    out << uR"(
// ---- Layout ----

#set page(width: page-width, height: page-height, margin: 0pt)
#set text(font: font, top-edge: "ascender", bottom-edge: "descender")

#let rows-in-file = csv(data-file)
#let names = rows-in-file.at(0).map(name => name.trim("\u{feff}"))
#let items = rows-in-file.slice(1).map(row => names.zip(row).to-dict())

#let field = regex("\{([^{}]+)\}")
#let fill(template, item) = {
  let parts = template.split(" | ").filter(part => {
    let used = part.matches(field).map(m => m.captures.at(0))
    used.len() == 0 or used.any(name => item.at(name, default: "") != "")
  })
  parts.map(part => part.replace(field, m => item.at(m.captures.at(0), default: ""))).join(" | ", default: "")
}

#let text-line(line, item, width, factor) = {
  let content = fill(line.text, item)
  if content == "" { return none }
  let styled(size) = text(size: size, weight: if line.bold { "bold" } else { "regular" }, content)
  let size = line.size * factor
  let needed = measure(styled(size)).width
  if needed > width { size = size * (width / needed) * 0.99 }
  block(width: width, align(line.align, styled(size)))
}

#let text-block(item, width, height) = {
  let at-size(factor) = stack(
    spacing: 1pt * factor,
    ..lines.map(line => text-line(line, item, width, factor)).filter(line => line != none),
  )
  let factors = range(20, 5, step: -1).map(n => n / 20)
  let fitting = factors.find(factor => measure(at-size(factor)).height <= height)
  at-size(if fitting == none { factors.last() } else { fitting })
}

#let natural-width(item) = calc.max(0pt, ..lines.map(line => measure(text(
  size: line.size,
  weight: if line.bold { "bold" } else { "regular" },
  fill(line.text, item),
)).width))

#let place-text(item, x, y, width, height) = {
  if text-place == none {
    place(top + left, dx: x, dy: y, text-block(item, width, height))
  } else {
    let wanted = if text-place.width == auto { natural-width(item) + 0.01pt } else { text-place.width.to-absolute() }
    let body = text-block(item, calc.min(width.to-absolute(), wanted), height)
    let size = measure(body)
    let inside(position, low, room) = calc.max(low, calc.min(position, low + room))
    place(
      top + left,
      dx: inside(text-place.x - size.width * text-place.across, x, width - size.width),
      dy: inside(text-place.y - size.height * text-place.down, y, height - size.height),
      body,
    )
  }
}

#let label(item) = box(
  width: label-width,
  height: label-height,
  clip: true,
  stroke: if outline-labels { 0.4pt + luma(170) },
  context {
    let code = item.at(code-column, default: "")
    if show-qr and code != "" {
      place(top + left, dx: qr-x, dy: qr-y, qrcode(code, width: qr-size, height: qr-size))
    }
    if show-bars and code != "" {
      // "stretch" keeps every bar; the default would cut off the ends of a narrow barcode.
      place(top + left, dx: bar-x, dy: bar-y, barcode(
        code, "Code128", options: (show-hrt: false), width: bar-width, height: bar-height, fit: "stretch",
      ))
    }
    if code == "" { // the text gets the whole label
      let width = label-width - inset-left - inset-right
      let height = label-height - inset-top - inset-bottom
      place-text(item, inset-left, inset-top, width, height)
    } else if text-width > 0pt and text-height > 0pt {
      place-text(item, text-x, text-y, text-width, text-height)
    }
  },
)

#let cells = range(skip).map(_ => none) + items.map(item => range(copies).map(_ => item)).flatten()
#for (number, page-cells) in cells.chunks(across * down).enumerate() {
  if number > 0 { pagebreak() }
  place(top + left, dx: margin-left, dy: margin-top, grid(
    columns: (label-width,) * across,
    rows: label-height,
    column-gutter: gap-x,
    row-gutter: gap-y,
    ..page-cells.map(item => if item == none { [] } else { label(item) }),
  ))
}
)"_s;
    out.flush();
    return s;
}

QByteArray labelCsv(const Table &data)
{
    QString text = csvLine(data.columns);
    for (const QList<QVariant> &row : data.rows) {
        QStringList cells;
        for (const QVariant &v : row)
            cells << cellText(v);
        text += csvLine(cells);
    }
    return "\xEF\xBB\xBF" + text.toUtf8(); // the mark lets Excel recognise UTF-8
}

LabelFiles::LabelFiles(const LabelDesign &design, const QString &title, const Table &table, const QString &pdfPath,
                       int copies, int skip)
{
    design.check();
    const QFileInfo info(pdfPath);
    const QString base = info.absolutePath() + u'/' + info.completeBaseName();
    pdf = info.absoluteFilePath();
    script = base + u".typ"_s;
    data = base + u"_data.csv"_s;
    scriptText = labelScript(design, title, QFileInfo(data).fileName(), copies, skip).toUtf8();
    dataText = labelCsv(table);
}

QStringList LabelFiles::changedFiles() const
{
    QStringList files;
    for (const auto &[path, text] : {std::pair(script, scriptText), std::pair(data, dataText)}) {
        if (QFileInfo::exists(path) && content(path) != text)
            files << path;
    }
    return files;
}

void LabelFiles::write() const
{
    const QString typst = findTypst();
    writeFile(script, scriptText);
    writeFile(data, dataText);
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(typst, typstArguments(script, pdf));
    if (!process.waitForStarted())
        throw Error(u"Cannot run typst: %1"_s.arg(process.errorString()));
    process.waitForFinished(-1);
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
        throw Error(u"typst failed:\n%1"_s.arg(QString::fromUtf8(process.readAll()).trimmed()));
}

QString findTypst()
{
    QString exe = QStandardPaths::findExecutable(u"typst"_s);
    if (exe.isEmpty()) {
        // Apps started from Finder or a launcher do not inherit the shell's PATH.
        const QString home = QDir::homePath();
        exe = QStandardPaths::findExecutable(
            u"typst"_s, {u"/opt/homebrew/bin"_s, u"/usr/local/bin"_s, home + u"/.cargo/bin"_s,
                         home + u"/.local/bin"_s});
    }
    if (exe.isEmpty())
        throw Error(u"The \"typst\" program was not found. Install it from https://typst.app "
                    "(macOS: brew install typst) and try again."_s);
    return exe;
}

QStringList typstArguments(const QString &script, const QString &output)
{
    return {u"compile"_s, script, output};
}
