// Toolbar icons: Font Awesome Free SVGs (CC BY 4.0, see
// resources/icons/LICENSE-FontAwesome.txt), the same set wsi-viewer uses.
// Rendered on demand at the exact size and device pixel ratio, tinted with
// the palette's text colour like CSS currentColor, so they stay sharp on
// high-DPI screens and follow light/dark palettes.
#pragma once

#include <QIcon>
#include <QString>

// `name` is a file in resources/icons without the extension, e.g. "map".
// `minus` adds a small minus badge (bottom left): the subtract versions of
// the drawing tools.
QIcon faIcon(const QString& name, bool minus = false);
