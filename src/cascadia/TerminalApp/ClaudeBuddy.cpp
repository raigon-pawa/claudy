// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#include "pch.h"
#include "ClaudeBuddy.h"

using namespace winrt::Windows::UI::Xaml;

using Sprite = std::array<std::wstring_view, ClaudeBuddy::Height>;

// In the order of the Pose enumeration. Each character is a pixel, and the colors are below.
static constexpr std::array<Sprite, static_cast<size_t>(ClaudeBuddy::Pose::Count)> Sprites{
    // Walk1
    Sprite{
        L"............###...",
        L"...........#WWW#..",
        L"...........#WKW#..",
        L"...........#WWWOO.",
        L"...........#WW#...",
        L"...........#WW#...",
        L"..#........#WW#...",
        L".#K######..#WW#...",
        L".#KKGGWWW##WWW#...",
        L"..#KKGGWWWWWWW#...",
        L"...#WWWWWWWWW#....",
        L"....#WWWWWWW#.....",
        L".....#######......",
        L"......O...O.......",
        L".....O.....O......",
        L".....OO....OO.....",
    },
    // Walk2
    Sprite{
        L"............###...",
        L"...........#WWW#..",
        L"...........#WKW#..",
        L"...........#WWWOO.",
        L"...........#WW#...",
        L"...........#WW#...",
        L"..#........#WW#...",
        L".#K######..#WW#...",
        L".#KKGGWWW##WWW#...",
        L"..#KKGGWWWWWWW#...",
        L"...#WWWWWWWWW#....",
        L"....#WWWWWWW#.....",
        L".....#######......",
        L".......O.O........",
        L".......O.O........",
        L".......OOOO.......",
    },
    // Honk
    Sprite{
        L"............###...",
        L"...........#WWW#OO",
        L"...........#WKWOO.",
        L"...........#WWW#..",
        L"...........#WW#OO.",
        L"...........#WW#...",
        L"..#........#WW#...",
        L".#K######..#WW#...",
        L".#KKGGWWW##WWW#...",
        L"..#KKGGWWWWWWW#...",
        L"...#WWWWWWWWW#....",
        L"....#WWWWWWW#.....",
        L".....#######......",
        L"......O...O.......",
        L"......O...O.......",
        L"......OO..OO......",
    },
    // Happy
    Sprite{
        L"....##......###...",
        L"...#KK#....#WWW#..",
        L"...#KKW#...#WKW#..",
        L"....#KWW#..#WWWOO.",
        L".....#WWG#.#WW#...",
        L"......#WGG##WW#...",
        L"..#....#WGG#WW#...",
        L".#K######WWWWW#...",
        L".#KKWWWWWWWWWW#...",
        L"..#KKWWWWWWWWW#...",
        L"...#WWWWWWWWW#....",
        L"....#WWWWWWW#.....",
        L".....#######......",
        L"......O...O.......",
        L"......O...O.......",
        L"......OO..OO......",
    },
    // Sad
    Sprite{
        L"..................",
        L"..................",
        L"..................",
        L"..................",
        L"..................",
        L"............####..",
        L"..#........#WWWW#.",
        L".#K######.#WWWKW#.",
        L".#KKGGWWW##WWWWWOO",
        L"..#KKGGWWWWWW###..",
        L"...#WWWWWWWWW#....",
        L"....#WWWWWWW#.....",
        L".....#######......",
        L"......O...O.......",
        L"......O...O.......",
        L"......OO..OO......",
    },
    // Sleep
    Sprite{
        L".............ZZZ..",
        L"...............Z..",
        L"..............Z...",
        L".............ZZZ..",
        L"..................",
        L"..................",
        L"..................",
        L"......######......",
        L"....##WWWWWW##....",
        L"..##GGGWWWWWWW#...",
        L".#KKKGGGWW####W#..",
        L".#KKGGGWW#WWWW#...",
        L"..##WWWWW#WKKWOO..",
        L"...#WWWWWW####....",
        L"....#########.....",
        L"..................",
    },
};

static constexpr std::array Colors{
    std::pair{ L'#', winrt::Windows::UI::Color{ 0xff, 0x3a, 0x3a, 0x46 } }, // outline
    std::pair{ L'W', winrt::Windows::UI::Color{ 0xff, 0xff, 0xff, 0xff } },
    std::pair{ L'G', winrt::Windows::UI::Color{ 0xff, 0xcd, 0xd4, 0xe0 } }, // shadow
    std::pair{ L'K', winrt::Windows::UI::Color{ 0xff, 0x1e, 0x1e, 0x24 } }, // wing tips and eyes
    std::pair{ L'O', winrt::Windows::UI::Color{ 0xff, 0xff, 0x96, 0x32 } }, // beak and feet
    std::pair{ L'Z', winrt::Windows::UI::Color{ 0xff, 0x8a, 0x8a, 0x96 } },
};

// Method Description:
// - Draws the goose with vector graphics, because a bitmap would be blurry at most display scales.
Controls::Canvas ClaudeBuddy::Draw(const Pose pose)
{
    const auto& sprite = til::at(Sprites, static_cast<size_t>(pose));

    Controls::Canvas canvas;
    canvas.Width(Width);
    canvas.Height(Height);

    for (const auto& [ch, color] : Colors)
    {
        // All pixels of a color are a single shape. Otherwise there'd be thin gaps between them.
        Media::GeometryGroup group;
        group.FillRule(Media::FillRule::Nonzero);

        for (size_t y = 0; y < sprite.size(); ++y)
        {
            const auto row = til::at(sprite, y);
            for (auto begin = row.find(ch); begin != std::wstring_view::npos;)
            {
                const auto end = std::min(row.find_first_not_of(ch, begin), row.size());
                Media::RectangleGeometry pixels;
                pixels.Rect({ static_cast<float>(begin), static_cast<float>(y), static_cast<float>(end - begin), 1.0f });
                group.Children().Append(pixels);
                begin = row.find(ch, end);
            }
        }

        if (group.Children().Size() != 0)
        {
            Shapes::Path path;
            path.Data(group);
            path.Fill(Media::SolidColorBrush{ color });
            canvas.Children().Append(path);
        }
    }
    return canvas;
}
