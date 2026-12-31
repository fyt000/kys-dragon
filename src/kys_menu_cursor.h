#pragma once

#include "kys_ui_actions.h"
#include <algorithm>
#include <optional>

namespace kysppc::ui
{
// The painter and pointer hit testing both use the same visible window.
// A list wraps vertically, the bag wraps within a row, and a grid stops at its ends.
class MenuCursor
{
public:
    enum class Navigation
    {
        List,
        Grid,
        Inventory
    };

    explicit MenuCursor(int count, int initial = 0) : MenuCursor(Navigation::List, count, 1, count, initial) { }

    MenuCursor(Navigation navigation, int count, int columns, int rows, int initial = 0) :
        navigation_(navigation),
        count_(count),
        columns_(columns),
        totalRows_((count + columns - 1) / columns),
        rows_(std::clamp(rows, 1, std::max(1, totalRows_))),
        selected_(std::clamp(initial, 0, std::max(0, count - 1))),
        top_(std::max(0, selected_ / columns - rows_ + 1))
    {
    }

    int selected() const { return selected_; }

    int first() const { return top_ * columns_; }

    int end() const { return std::min(count_, first() + rows_ * columns_); }

    int topRow() const { return top_; }

    int rows() const { return rows_; }

    int totalRows() const { return totalRows_; }

    // A hit is relative to the visible window. A click on padding or an
    // unfilled cell cannot activate the previous selection.
    std::optional<int> apply(const UiAction& action, int hit)
    {
        if (action.kind == UiActionKind::Cancel) return -1;
        if (!count_) return action.kind == UiActionKind::Confirm ? std::optional<int>{ -1 } : std::nullopt;
        if (action.kind == UiActionKind::Confirm && !action.fromPointer()) return selected_;
        if (action.kind == UiActionKind::PointerMove || action.kind == UiActionKind::Confirm)
        {
            if (hit < 0 || first() + hit >= end()) return std::nullopt;
            selected_ = first() + hit;
            if (action.kind == UiActionKind::Confirm) return selected_;
        }
        else if (action.kind == UiActionKind::Scroll)
        {
            top_ = std::clamp(top_ + action.dy, 0, totalRows_ - rows_);
            selected_ = std::clamp(selected_, first(), end() - 1);
        }
        else if (action.kind == UiActionKind::Navigate || action.kind == UiActionKind::PageSelection)
        {
            const bool page = action.kind == UiActionKind::PageSelection;
            if (navigation_ == Navigation::List)
            {
                if (!page) selected_ = (selected_ + action.dy + count_) % count_;
            }
            else if (navigation_ == Navigation::Inventory && !page)
            {
                const int row = selected_ / columns_, start = row * columns_;
                const int length = std::min(columns_, count_ - start);
                if (action.dx)
                    selected_ = start + (selected_ - start + length + action.dx) % length;
                else if (row + action.dy >= 0 && row + action.dy < totalRows_)
                    selected_ = std::min(count_ - 1, selected_ + action.dy * columns_);
            }
            else
            {
                const int delta = action.dy * (page ? rows_ : 1);
                selected_ = std::clamp(selected_ + action.dx + delta * columns_, 0, count_ - 1);
                if (page && navigation_ == Navigation::Grid) top_ = std::clamp(top_ + delta, 0, totalRows_ - rows_);
            }
            const int row = selected_ / columns_;
            top_ = std::clamp(top_, std::max(0, row - rows_ + 1), row);
        }
        return std::nullopt;
    }

private:
    Navigation navigation_;
    int count_, columns_, totalRows_, rows_, selected_, top_;
};
}
