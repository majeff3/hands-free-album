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
            m_displayed=m_list.current;
            m_duration=std::chrono::milliseconds(durationMs);
            m_direction=1;
            m_holding=false;
            m_deadline.reset();
            return ++m_token;
        }
        bool active() const { return m_list.current<m_list.paths.size(); }
        bool holding() const { return m_holding; }
        bool targetIsDisplayed() const { return active() && m_list.current==m_displayed; }
        bool accepts(Token token) const { return active() && token==m_token; }
        Token token() const { return m_token; }
        fs::path const& target() const { return m_list.paths.at(m_list.current); }
        fs::path successor() const
        {
            return active() && m_list.current+1<m_list.paths.size() ? m_list.paths[m_list.current+1] : fs::path{};
        }
        std::optional<Clock::time_point> deadline() const { return m_deadline; }
        void displayed(Token token) { if (accepts(token)) m_displayed=m_list.current; }
        bool shown(Token token,Clock::time_point now)
        {
            if (!accepts(token) || m_holding || m_deadline) return false;
            m_displayed=m_list.current;
            m_deadline=now+m_duration;
            return true;
        }
        void stop()
        {
            m_list={}; ++m_token; m_deadline.reset(); m_holding=false;
        }
        // A key at the boundary still invalidates the old deadline and starts a full dwell.
        void move(int direction)
        {
            if (!active()) return;
            m_direction=direction;
            m_list.move(direction);
            ++m_token; m_deadline.reset(); m_holding=false;
        }
        bool expired(Token token,Clock::time_point now)
        {
            if (!accepts(token) || !m_deadline || now<*m_deadline) return false;
            if (m_list.current+1<m_list.paths.size()) move(1); else hold();
            return true;
        }
        void failed(Token token)
        {
            if (!accepts(token)) return;
            if (m_list.move(m_direction)) { ++m_token; m_deadline.reset(); }
            else hold();
        }
    private:
        void hold()
        {
            m_list.current=m_displayed;
            m_holding=true;
            m_deadline.reset();
            ++m_token;
        }
        Playlist m_list;
        std::chrono::milliseconds m_duration{3000};
        std::optional<Clock::time_point> m_deadline;
        int m_direction{1};
        size_t m_displayed{};
        bool m_holding{};
        Token m_token{};
    };
}
