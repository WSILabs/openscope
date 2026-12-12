// Toolbar icons: Font Awesome Free SVGs (CC BY 4.0, see
// resources/icons/LICENSE-FontAwesome.txt), the same set wsi-viewer uses.
// Rendered on demand at the exact size and device pixel ratio, tinted with
// the palette's text color like CSS currentColor, so they stay sharp on
// high-DPI screens and follow light/dark palettes.
#pragma once

#include <QBrush>
#include <QIcon>
#include <QRectF>

class QPainter;
#include <QString>

// `name` is a file in resources/icons without the extension, e.g. "map".
// `minus` adds a small minus badge (bottom left): the subtract versions of
// the drawing tools.
QIcon faIcon(const QString& name, bool minus = false);

// Paints icon `name` into `rect` filled with `brush` (a gradient makes it
// full color), instead of tinting it.
void paintFaIcon(QPainter* p, const QRectF& rect, const QString& name, const QBrush& brush);

// The light/dark switch's icon: a sun (`dark` false) or a moon.
QIcon themeIcon(bool dark);

// A microscope objective with the ISO 8578 color band for `magnification`
// (2x brown, 4x red, 10x yellow, 20x green, 40x light blue, ...), drawn at
// the size asked for.
QIcon objectiveIcon(double magnification);
