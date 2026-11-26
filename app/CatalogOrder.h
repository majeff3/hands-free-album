#pragma once
#include "Catalog.h"

namespace album
{
    // Both list queries use alias n. The same tuple orders cached covers and playback.
    inline char const* orderBy(Sort sort)
    {
        switch (sort)
        {
        case Sort::NameAsc: return "n.name_rank ASC";
        case Sort::DateAsc: return "n.mtime_utc ASC,n.name_rank ASC";
        case Sort::DateDesc: return "n.mtime_utc DESC,n.name_rank ASC";
        default: return "n.name_rank DESC";
        }
    }
    inline char const* afterCursor(Sort sort)
    {
        switch (sort)
        {
        case Sort::NameAsc: return " AND n.name_rank>?4";
        case Sort::DateAsc: return " AND (n.mtime_utc,n.name_rank)>(?7,?4)";
        case Sort::DateDesc: return " AND n.mtime_utc<=?7 AND (n.mtime_utc<?7 OR n.name_rank>?4)";
        default: return " AND n.name_rank<?4";
        }
    }
}
