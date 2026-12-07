#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace album
{
    struct Size { double width{}, height{}; };

    struct PhotoGesture
    {
        double startX{}, startY{};
        int edge{};

        static int edgeAt(Size viewport, double x, double y)
        {
            if (x<0 || y<0 || x>=viewport.width || y>=viewport.height) return 0;
            const auto width=std::min(viewport.width/4, std::clamp(viewport.width/10,44.,96.));
            return x<width ? -1 : x>=viewport.width-width ? 1 : 0;
        }

        void move(double x, double y)
        {
            // A drag stays a drag even if the pointer returns to its starting point.
            if (std::abs(x-startX)>=4 || std::abs(y-startY)>=4) edge=0;
        }

        int release(Size viewport, double x, double y)
        {
            move(x,y);
            return edge==edgeAt(viewport,x,y) ? edge : 0;
        }
    };

    inline Size fit(Size image, Size viewport, double zoom = 1)
    {
        if (image.width <= 0 || image.height <= 0 || viewport.width <= 0 || viewport.height <= 0)
            return {};
        auto scale = std::min(viewport.width / image.width, viewport.height / image.height) * zoom;
        return {image.width * scale, image.height * scale};
    }

    class ViewerState
    {
    public:
        static constexpr std::array levels{25, 50, 75, 100, 125, 150, 200, 300, 400};
        std::uint64_t begin() { return ++m_request; }
        bool current(std::uint64_t request) const { return !m_closed && request == m_request; }
        void close() { m_closed = true; ++m_request; }
        void clear() { begin(); m_original={}; reset(); }
        bool commit(std::uint64_t request, Size original)
        {
            if (!current(request) || original.width <= 0 || original.height <= 0) return false;
            m_original = original;
            reset();
            return true;
        }
        void step(int direction) { m_level = std::clamp(m_level + direction, 0, int(levels.size()) - 1); }
        void reset() { m_level = 3; }
        int percent() const { return levels[m_level]; }
        Size original() const { return m_original; }
        Size display(Size viewport) const { return fit(m_original, viewport, percent() / 100.0); }
    private:
        Size m_original{};
        int m_level{3};
        std::uint64_t m_request{};
        bool m_closed{};
    };
}
