#include "Operations.h"

#include <QCoreApplication>
#include <QRegularExpression>
#include <QUuid>

#include <algorithm>

namespace ops {

namespace {

QString tr(const char* s) { return QCoreApplication::translate("Operations", s); }

// A cut along a line is this wide (level-0 px): far below a screen pixel,
// but enough for Clipper to separate the pieces.
constexpr double kCutWidth = 0.05;
constexpr double kNoArea = 1e-3;

struct Operands {
    std::vector<FeatureId> areas, lines;
};

Operands operands(const AnnotationModel& m, const std::vector<FeatureId>& ids) {
    Operands o;
    for (FeatureId id : ids) {
        const Feature* f = m.feature(id);
        if (!f || m.isLocked(id)) continue;
        if (geom::isArea(*f)) o.areas.push_back(id);
        else if (f->kind() == Feature::Kind::Line) o.lines.push_back(id);
    }
    return o;
}

// The feature with new area geometry (no longer a circle, if it was one).
Feature withGeometry(const Feature& f, geom::MultiPolygon mp) {
    Feature g = f;
    geom::setGeometry(g, std::move(mp));
    g.properties.remove(QStringLiteral("radius"));
    return g;
}

// A copy for a new shape: a fresh id in the same style.
Feature copyOf(const Feature& f) {
    Feature g = f;
    static const QRegularExpression re(QStringLiteral("^([A-Za-z]+)_\\d+$"));
    const QRegularExpressionMatch match = re.match(f.id);
    g.id = match.hasMatch() ? newFeatureId(match.captured(1)) : f.id.isEmpty() ? QString() : QUuid::createUuid().toString(QUuid::WithoutBraces);
    g.properties.remove(QStringLiteral("created"));
    return g;
}

// Collects the edits and applies them as one undo step.
struct Edit {
    std::vector<std::pair<FeatureId, Feature>> changed;
    std::vector<FeatureId> removed;
    std::vector<Feature> added;
    bool empty() const { return changed.empty() && removed.empty() && added.empty(); }

    void apply(AnnotationModel& m, const QString& text) {
        QUndoStack* undo = m.undoStack();
        undo->beginMacro(text);
        std::vector<FeatureId> result;
        for (const auto& c : changed) result.push_back(c.first);
        if (!changed.empty()) m.modify(std::move(changed), text);
        if (!removed.empty()) m.remove(removed, text);
        if (!added.empty())
            for (FeatureId id : m.addMany(std::move(added), text)) result.push_back(id);
        undo->endMacro();
        m.setSelection(std::move(result));
    }
};

geom::MultiPolygon areaOf(const AnnotationModel& m, FeatureId id) { return geom::fromFeature(*m.feature(id)); }

// Each polygon of a multipolygon as a shape of its own: the first keeps the
// feature's id.
void splitInto(Edit& e, FeatureId id, const Feature& f, const geom::MultiPolygon& pieces) {
    e.changed.emplace_back(id, withGeometry(f, {pieces[0]}));
    for (size_t i = 1; i < pieces.size(); ++i) e.added.push_back(withGeometry(copyOf(f), {pieces[i]}));
}

}  // namespace

QString name(Op op) {
    switch (op) {
    case Op::Merge: return tr("&Merge");
    case Op::Subtract: return tr("&Subtract");
    case Op::Intersect: return tr("&Intersect");
    case Op::Xor: return tr("E&xclusive Or (XOR)");
    case Op::FillHoles: return tr("&Fill Holes");
    case Op::RemoveSmall: return tr("&Remove Small Holes and Pieces…");
    case Op::Offset: return tr("&Expand / Contract…");
    case Op::Ring: return tr("Rin&g…");
    case Op::LineToArea: return tr("&Line to Area…");
    case Op::Simplify: return tr("Sim&plify…");
    case Op::Split: return tr("Spli&t");
    case Op::SplitByLine: return tr("Split &by Line");
    case Op::Inverse: return tr("Make I&nverse");
    case Op::ConvexHull: return tr("&Convex Hull");
    }
    return {};
}

bool needsParams(Op op) {
    return op == Op::RemoveSmall || op == Op::Offset || op == Op::Ring || op == Op::LineToArea || op == Op::Simplify;
}

QString unavailable(const AnnotationModel& m, const std::vector<FeatureId>& ids, Op op) {
    if (ids.empty()) return tr("Select some shapes first");
    const Operands o = operands(m, ids);
    if (o.areas.empty() && o.lines.empty()) {
        for (FeatureId id : ids)
            if (m.isLocked(id)) return tr("The selected shapes are locked");
    }
    switch (op) {
    case Op::Merge:
    case Op::Subtract:
    case Op::Intersect:
    case Op::Xor:
        return o.areas.size() >= 2 ? QString() : tr("Select two or more areas");
    case Op::FillHoles:
        if (o.areas.empty()) return tr("Select one or more areas");
        for (FeatureId id : o.areas)
            for (const auto& part : m.feature(id)->parts)
                if (part.size() > 1) return {};
        return tr("The selected areas have no holes");
    case Op::Split:
        for (FeatureId id : o.areas)
            if (m.feature(id)->parts.size() > 1) return {};
        return tr("Select an area made of separate pieces");
    case Op::SplitByLine:
        return !o.areas.empty() && !o.lines.empty() ? QString() : tr("Select an area and a line across it");
    case Op::LineToArea:
        return o.lines.empty() ? tr("Select one or more lines") : QString();
    case Op::Simplify:
        return o.areas.empty() && o.lines.empty() ? tr("Select areas or lines") : QString();
    case Op::RemoveSmall:
    case Op::Offset:
    case Op::Ring:
    case Op::Inverse:
    case Op::ConvexHull:
        return o.areas.empty() ? tr("Select one or more areas") : QString();
    }
    return {};
}

bool run(AnnotationModel& m, const std::vector<FeatureId>& ids, Op op, const Params& p, QString* message) {
    auto fail = [message](const QString& why) {
        if (message) *message = why;
        return false;
    };
    if (const QString why = unavailable(m, ids, op); !why.isEmpty()) return fail(why);
    const Operands o = operands(m, ids);
    QString text = name(op);
    text.remove(QLatin1Char('&'));
    text.remove(QStringLiteral("…"));
    Edit e;

    switch (op) {
    case Op::Merge:
    case Op::Intersect:
    case Op::Xor: {
        geom::MultiPolygon r = areaOf(m, o.areas[0]);
        if (op == Op::Merge) {
            std::vector<geom::MultiPolygon> all;
            for (FeatureId id : o.areas) all.push_back(areaOf(m, id));
            r = geom::unite(all);
        } else {
            for (size_t i = 1; i < o.areas.size(); ++i)
                r = op == Op::Intersect ? geom::intersect(r, areaOf(m, o.areas[i])) : geom::xorOf(r, areaOf(m, o.areas[i]));
        }
        if (r.empty() || geom::area(r) < kNoArea) return fail(op == Op::Intersect ? tr("The areas don't overlap") : tr("Nothing would be left"));
        e.changed.emplace_back(o.areas[0], withGeometry(*m.feature(o.areas[0]), std::move(r)));
        e.removed.assign(o.areas.begin() + 1, o.areas.end());
        break;
    }
    case Op::Subtract: {
        std::vector<geom::MultiPolygon> others;
        for (size_t i = 1; i < o.areas.size(); ++i) others.push_back(areaOf(m, o.areas[i]));
        const geom::MultiPolygon first = areaOf(m, o.areas[0]);
        const geom::MultiPolygon r = geom::subtract(first, geom::unite(others));
        if (std::abs(geom::area(r) - geom::area(first)) < kNoArea) return fail(tr("The areas don't overlap"));
        if (r.empty() || geom::area(r) < kNoArea) e.removed.push_back(o.areas[0]);
        else e.changed.emplace_back(o.areas[0], withGeometry(*m.feature(o.areas[0]), r));
        break;
    }
    case Op::FillHoles:
        for (FeatureId id : o.areas) {
            const Feature& f = *m.feature(id);
            geom::MultiPolygon r;
            bool holes = false;
            for (const auto& part : f.parts) {
                holes = holes || part.size() > 1;
                r.push_back({part[0]});
            }
            if (holes) e.changed.emplace_back(id, withGeometry(f, geom::normalized(r)));
        }
        break;
    case Op::RemoveSmall:
        for (FeatureId id : o.areas) {
            const Feature& f = *m.feature(id);
            geom::MultiPolygon r;
            bool dropped = false;
            for (const auto& part : f.parts) {
                geom::Polygon poly{part[0]};
                for (size_t h = 1; h < part.size(); ++h) {
                    if (geom::ringArea(part[h]) < p.minHole) dropped = true;
                    else poly.push_back(part[h]);
                }
                if (geom::area({poly}) < p.minPiece) dropped = true;
                else r.push_back(std::move(poly));
            }
            if (!dropped) continue;
            if (r.empty()) e.removed.push_back(id);
            else e.changed.emplace_back(id, withGeometry(f, std::move(r)));
        }
        if (e.empty()) return fail(tr("No holes or pieces are that small"));
        break;
    case Op::Offset:
    case Op::Ring:
        if (p.distance == 0 || (op == Op::Ring && p.distance < 0)) return fail(tr("Give a distance"));
        for (FeatureId id : o.areas) {
            const geom::MultiPolygon a = areaOf(m, id);
            geom::MultiPolygon r = op == Op::Offset ? geom::offset(a, p.distance, p.join)
                                                    : geom::subtract(geom::offset(a, p.distance, p.join), geom::offset(a, -p.distance, p.join));
            if (r.empty() || geom::area(r) < kNoArea) e.removed.push_back(id);
            else e.changed.emplace_back(id, withGeometry(*m.feature(id), std::move(r)));
        }
        break;
    case Op::LineToArea:
        if (p.distance <= 0) return fail(tr("Give a width"));
        for (FeatureId id : o.lines) {
            const Feature& f = *m.feature(id);
            std::vector<geom::MultiPolygon> bands;
            for (const auto& part : f.parts)
                if (!part.empty()) bands.push_back(geom::buffer(part[0], p.distance));
            geom::MultiPolygon r = geom::unite(bands);
            if (r.empty()) continue;
            Feature g = withGeometry(f, std::move(r));
            g.properties.remove(QStringLiteral("type"));  // line / arrow
            e.changed.emplace_back(id, std::move(g));
        }
        break;
    case Op::Simplify:
        if (p.tolerance <= 0) return fail(tr("Give a tolerance"));
        for (FeatureId id : o.areas) {
            const geom::MultiPolygon a = areaOf(m, id);
            geom::MultiPolygon r = geom::simplify(a, p.tolerance);
            if (!r.empty() && geom::vertexCount(r) < geom::vertexCount(a)) e.changed.emplace_back(id, withGeometry(*m.feature(id), std::move(r)));
        }
        for (FeatureId id : o.lines) {
            Feature g = *m.feature(id);
            bool fewer = false;
            for (auto& part : g.parts) {
                const QPolygonF s = geom::simplifyLine(part[0], p.tolerance);
                fewer = fewer || s.size() < part[0].size();
                part[0] = s;
            }
            if (fewer) e.changed.emplace_back(id, std::move(g));
        }
        if (e.empty()) return fail(tr("Nothing to simplify at that tolerance"));
        break;
    case Op::Split:
        for (FeatureId id : o.areas) {
            const Feature& f = *m.feature(id);
            if (f.parts.size() > 1) splitInto(e, id, f, geom::fromFeature(f));
        }
        break;
    case Op::SplitByLine: {
        std::vector<geom::MultiPolygon> cuts;
        for (FeatureId id : o.lines)
            for (const auto& part : m.feature(id)->parts) cuts.push_back(geom::buffer(part[0], kCutWidth, geom::Join::Square));
        const geom::MultiPolygon cut = geom::unite(cuts);
        for (FeatureId id : o.areas) {
            const geom::MultiPolygon a = areaOf(m, id);
            const geom::MultiPolygon pieces = geom::subtract(a, cut);
            if (pieces.size() > a.size()) splitInto(e, id, *m.feature(id), pieces);
        }
        if (e.empty()) return fail(tr("The lines don't cut across an area"));
        e.removed = o.lines;  // the cuts are used up
        break;
    }
    case Op::Inverse: {
        if (p.slide.isEmpty()) return fail(tr("Open a slide first"));
        std::vector<geom::MultiPolygon> all;
        for (FeatureId id : o.areas) all.push_back(areaOf(m, id));
        const QRectF s = p.slide;
        const geom::MultiPolygon frame{{QPolygonF{s.topLeft(), s.topRight(), s.bottomRight(), s.bottomLeft(), s.topLeft()}}};
        geom::MultiPolygon r = geom::subtract(frame, geom::unite(all));
        if (r.empty() || geom::area(r) < kNoArea) return fail(tr("The areas cover the whole slide"));
        Feature g = withGeometry(copyOf(*m.feature(o.areas[0])), std::move(r));
        const QString was = g.name();
        g.properties[QStringLiteral("name")] = was.isEmpty() ? tr("Inverse") : tr("Inverse of %1").arg(was);
        e.added.push_back(std::move(g));
        break;
    }
    case Op::ConvexHull:
        for (FeatureId id : o.areas) {
            const Feature& f = *m.feature(id);
            std::vector<QPointF> pts;
            for (const auto& part : f.parts) pts.insert(pts.end(), part[0].begin(), part[0].end());
            QPolygonF hull = geom::convexHull(std::move(pts));
            if (!hull.isEmpty()) e.changed.emplace_back(id, withGeometry(f, {{hull}}));
        }
        break;
    }
    if (e.empty()) return fail(tr("Nothing to change"));
    e.apply(m, text);
    return true;
}

}  // namespace ops
