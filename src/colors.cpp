#include "colors.h"

#include <QHash>

QColor manimColor(const QString &name) {
    // manim.utils.color.manim_colors, as of Manim 0.22.
    static const QHash<QString, QRgb> colors{
        {"BLACK", 0x000000}, {"BLUE", 0x58C4DD}, {"BLUE_A", 0xC7E9F1}, {"BLUE_B", 0x9CDCEB}, {"BLUE_C", 0x58C4DD},
        {"BLUE_D", 0x29ABCA}, {"BLUE_E", 0x236B8E}, {"DARKER_GRAY", 0x222222}, {"DARKER_GREY", 0x222222},
        {"DARK_BLUE", 0x236B8E}, {"DARK_BROWN", 0x8B4513}, {"DARK_GRAY", 0x444444}, {"DARK_GREY", 0x444444},
        {"GOLD", 0xF0AC5F}, {"GOLD_A", 0xF7C797}, {"GOLD_B", 0xF9B775}, {"GOLD_C", 0xF0AC5F}, {"GOLD_D", 0xE1A158},
        {"GOLD_E", 0xC78D46}, {"GRAY", 0x888888}, {"GRAY_A", 0xDDDDDD}, {"GRAY_B", 0xBBBBBB},
        {"GRAY_BROWN", 0x736357}, {"GRAY_C", 0x888888}, {"GRAY_D", 0x444444}, {"GRAY_E", 0x222222},
        {"GREEN", 0x83C167}, {"GREEN_A", 0xC9E2AE}, {"GREEN_B", 0xA6CF8C}, {"GREEN_C", 0x83C167},
        {"GREEN_D", 0x77B05D}, {"GREEN_E", 0x699C52}, {"GREY", 0x888888}, {"GREY_A", 0xDDDDDD}, {"GREY_B", 0xBBBBBB},
        {"GREY_BROWN", 0x736357}, {"GREY_C", 0x888888}, {"GREY_D", 0x444444}, {"GREY_E", 0x222222},
        {"LIGHTER_GRAY", 0xDDDDDD}, {"LIGHTER_GREY", 0xDDDDDD}, {"LIGHT_BROWN", 0xCD853F}, {"LIGHT_GRAY", 0xBBBBBB},
        {"LIGHT_GREY", 0xBBBBBB}, {"LIGHT_PINK", 0xDC75CD}, {"LOGO_BLACK", 0x343434}, {"LOGO_BLUE", 0x525893},
        {"LOGO_GREEN", 0x87C2A5}, {"LOGO_RED", 0xE07A5F}, {"LOGO_WHITE", 0xECE7E2}, {"MAROON", 0xC55F73},
        {"MAROON_A", 0xECABC1}, {"MAROON_B", 0xEC92AB}, {"MAROON_C", 0xC55F73}, {"MAROON_D", 0xA24D61},
        {"MAROON_E", 0x94424F}, {"ORANGE", 0xFF862F}, {"PINK", 0xD147BD}, {"PURE_BLUE", 0x0000FF},
        {"PURE_CYAN", 0x00FFFF}, {"PURE_GREEN", 0x00FF00}, {"PURE_MAGENTA", 0xFF00FF}, {"PURE_RED", 0xFF0000},
        {"PURE_YELLOW", 0xFFFF00}, {"PURPLE", 0x9A72AC}, {"PURPLE_A", 0xCAA3E8}, {"PURPLE_B", 0xB189C6},
        {"PURPLE_C", 0x9A72AC}, {"PURPLE_D", 0x715582}, {"PURPLE_E", 0x644172}, {"RED", 0xFC6255},
        {"RED_A", 0xF7A1A3}, {"RED_B", 0xFF8080}, {"RED_C", 0xFC6255}, {"RED_D", 0xE65A4C}, {"RED_E", 0xCF5044},
        {"TEAL", 0x5CD0B3}, {"TEAL_A", 0xACEAD7}, {"TEAL_B", 0x76DDC0}, {"TEAL_C", 0x5CD0B3}, {"TEAL_D", 0x55C1A7},
        {"TEAL_E", 0x49A88F}, {"WHITE", 0xFFFFFF}, {"YELLOW", 0xF7D96F}, {"YELLOW_A", 0xFFF1B6},
        {"YELLOW_B", 0xFFEA94}, {"YELLOW_C", 0xF7D96F}, {"YELLOW_D", 0xF4D345}, {"YELLOW_E", 0xE8C11C},
    };
    const auto found = colors.constFind(name);
    return found == colors.constEnd() ? QColor() : QColor(*found);
}
