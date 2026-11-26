#pragma once
#include "Catalog.h"
#include <chrono>

namespace album
{
    class Playback
    {
    public:
        using Clock=std::chrono::steady_clock;
        using Token=std::uint64_t;
        Token start(Playlist list,int durationMs)
        {
            m_list=std::move(list);
            m_duration=std::chrono::milliseconds(durationMs);
            m_direction=1;
            m_deadline.reset();
            return ++m_token;
        }
        bool active() const { return m_list.current<m_list.paths.size(); }
        bool accepts(Token token) const { return active() && token==m_token; }
        Token token() const { return m_token; }
        fs::path const& target() const { return m_list.paths.at(m_list.current); }
        fs::path successor() const
        {
            return active() && m_list.current+1<m_list.paths.size() ? m_list.paths[m_list.current+1] : fs::path{};
        }
        std::optional<Clock::time_point> deadline() const { return m_deadline; }
        void shown(Token token,Clock::time_point now)
        {
            if (accepts(token) && !m_deadline) m_deadline=now+m_duration;
        }
        void stop()
        {
            m_list={}; ++m_token; m_deadline.reset();
        }
        // A key at the boundary still invalidates the old deadline and starts a full dwell.
        void move(int direction)
        {
            if (!active()) return;
            m_direction=direction;
            if (canMove(direction)) advance(direction);
            ++m_token; m_deadline.reset();
        }
        bool expired(Token token,Clock::time_point now)
        {
            if (!accepts(token) || !m_deadline || now<*m_deadline) return false;
            if (canMove(1)) move(1); else stop();
            return true;
        }
        void failed(Token token)
        {
            if (!accepts(token)) return;
            if (canMove(m_direction)) move(m_direction); else stop();
        }
    private:
        bool canMove(int direction) const { return direction>0 ? m_list.current+1<m_list.paths.size() : m_list.current>0; }
        void advance(int direction) { if (direction>0) ++m_list.current; else --m_list.current; }
        Playlist m_list;
        std::chrono::milliseconds m_duration{3000};
        std::optional<Clock::time_point> m_deadline;
        int m_direction{1};
        Token m_token{};
    };
}
