#pragma once
#include "Catalog.h"
#include <algorithm>
#include <deque>
#include <utility>

namespace album
{
    struct LibraryLocation
    {
        std::string rootId;
        fs::path folder;
        Sort sort{Sort::NameDesc};
        std::vector<std::optional<Cursor>> pages;
        int pageSize{};

        bool samePlace(LibraryLocation const& other) const
        {
            return rootId==other.rootId && folder==other.folder;
        }
    };

    class LibraryHistory
    {
        using Stack=std::deque<LibraryLocation>;
        Stack m_back,m_forward;

        static void push(Stack& stack,LibraryLocation location)
        {
            // Keep positions, never an album's complete list of file names.
            for (auto& cursor:location.pages)
                if (cursor && cursor->files)
                {
                    cursor->files.reset();
                    cursor->imageBookmark=true;
                }
            if (stack.size()>=128) stack.pop_front();
            stack.push_back(std::move(location));
        }

        static std::optional<LibraryLocation> pop(Stack& stack)
        {
            if (stack.empty()) return {};
            auto destination=std::move(stack.back());
            stack.pop_back();
            return destination;
        }

    public:
        void visit(LibraryLocation current,LibraryLocation const& destination)
        {
            if (current.samePlace(destination)) return;
            push(m_back,std::move(current));
            m_forward.clear();
        }

        std::optional<LibraryLocation> move(bool forward,LibraryLocation current)
        {
            auto& source=forward ? m_forward : m_back;
            while (!source.empty() && source.back().samePlace(current)) source.pop_back();
            if (source.empty()) return {};
            push(forward ? m_back : m_forward,std::move(current));
            return pop(source);
        }

        void forget(LibraryLocation const& missing)
        {
            for (auto stack:{&m_back,&m_forward})
                std::erase_if(*stack,[&](auto const& location){ return location.samePlace(missing); });
        }

        // The attempted destination no longer exists. Continue the move, or unwind to
        // the place we left, without putting the missing location on the opposite stack.
        std::optional<LibraryLocation> skipMissing(bool& forward)
        {
            if (auto next=pop(forward ? m_forward : m_back)) return next;
            forward=!forward;
            return pop(forward ? m_forward : m_back);
        }

        void rootsChanged(std::vector<Root> const& roots)
        {
            for (auto stack:{&m_back,&m_forward})
            {
                for (auto& location:*stack)
                    if (location.rootId.empty()) location.pages.clear();
                std::erase_if(*stack,[&](auto const& location){
                    return !location.rootId.empty() && std::none_of(roots.begin(),roots.end(),
                        [&](auto const& root){ return root.id==location.rootId; });
                });
            }
        }
    };
}
