// Added for Tree MD: this file is not a part of lunasvg.
//
// A picture may come from anywhere, and a few lines of SVG can stand for more elements than any computer can draw: a "use"
// of a "use" of a "use", patterns filled with patterns. What takes more than this is given up, by an exception.
#ifndef TREEMD_LUNASVG_LIMITS_H
#define TREEMD_LUNASVG_LIMITS_H

#include <chrono>
#include <stdexcept>

namespace lunasvg {

class Limits {
public:
    static constexpr int MaxElements = 200000;
    static constexpr int MaxDepth = 256;    // of what is written
    static constexpr int MaxUseDepth = 512; // of the parents of a "use"
    static constexpr std::chrono::seconds MaxTime{5};

    static void begin()
    {
        elements() = 0;
        end() = std::chrono::steady_clock::now() + MaxTime;
    }
    static void checkTime()
    {
        if(std::chrono::steady_clock::now() > end()) {
            throw std::runtime_error("The picture takes too long to draw.");
        }
    }
    static void addElement()
    {
        if(++elements() > MaxElements) {
            throw std::runtime_error("The picture has too many parts.");
        }
    }
    static void checkDepth(int depth, int max)
    {
        if(depth > max) {
            throw std::runtime_error("The parts of the picture are too deep in each other.");
        }
    }

private:
    static int& elements() { static thread_local int count = 0; return count; }
    static std::chrono::steady_clock::time_point& end() { static thread_local std::chrono::steady_clock::time_point time; return time; }
};

} // namespace lunasvg

#endif // TREEMD_LUNASVG_LIMITS_H
