/*
 * tests_state_machine.cpp
 *
 * Copyright 2009-2027
 * Giuseppe Penone <giuspen@gmail.com>
 * Evgenii Gurianov <https://github.com/txe>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston,
 * MA 02110-1301, USA.
 */

#include "ct_state_machine.h"
#include "tests_common.h"

namespace {

class DummyWidgetState : public CtAnchoredWidgetState
{
public:
    DummyWidgetState(int charOffset, const std::string& justification, std::string payload)
     : CtAnchoredWidgetState{charOffset, justification}
     , payload{std::move(payload)}
    {}

    bool equal(std::shared_ptr<CtAnchoredWidgetState> state) override {
        return state and charOffset == state->charOffset and same_payload(*state);
    }

    bool same_payload(const CtAnchoredWidgetState& other) const override {
        const auto* o = dynamic_cast<const DummyWidgetState*>(&other);
        return o and justification == o->justification and payload == o->payload;
    }

    CtAnchoredWidget* to_widget(CtMainWin* /*pCtMainWin*/) override { return nullptr; }

    std::string payload;
};

CtUndoBufferElement make_text(const Glib::ustring& text,
                              std::vector<std::pair<std::string, std::string>> attrs = {})
{
    return CtUndoBufferElement::make_text(std::make_shared<CtUndoTextSpan>(text, std::move(attrs)));
}

CtUndoBufferElement make_widget(int offset, const std::string& payload, const std::string& just = "left")
{
    return CtUndoBufferElement::make_widget(std::make_shared<DummyWidgetState>(offset, just, payload));
}

} // namespace

TEST(StateMachineDiffTests, EmptyAndIdentical)
{
    std::vector<CtUndoBufferElement> empty;
    const auto dEmpty = ct_compute_undo_diff(empty, empty);
    EXPECT_TRUE(dEmpty.is_empty());
    EXPECT_EQ(0, dEmpty.oldTotalLen);
    EXPECT_EQ(0, dEmpty.newTotalLen);

    std::vector<CtUndoBufferElement> a{make_text("Hello "), make_widget(6, "img1"), make_text(" world")};
    const auto dSame = ct_compute_undo_diff(a, a);
    EXPECT_TRUE(dSame.is_empty());
    EXPECT_EQ(13, dSame.oldTotalLen);
    EXPECT_EQ(13, dSame.newTotalLen);
}

TEST(StateMachineDiffTests, TextInsertDeleteAndReplace)
{
    // Insert at middle
    const auto dIns = ct_compute_undo_diff(
        {make_text("Hello world")},
        {make_text("Hello big world")});
    EXPECT_EQ(6, dIns.oldStart);
    EXPECT_EQ(6, dIns.oldEnd);
    EXPECT_EQ(6, dIns.newStart);
    EXPECT_EQ(10, dIns.newEnd);

    // Delete at middle
    const auto dDel = ct_compute_undo_diff(
        {make_text("Hello big world")},
        {make_text("Hello world")});
    EXPECT_EQ(6, dDel.oldStart);
    EXPECT_EQ(10, dDel.oldEnd);
    EXPECT_EQ(6, dDel.newStart);
    EXPECT_EQ(6, dDel.newEnd);

    // Replace at start ("alpha" and "gamma" share trailing 'a')
    const auto dStart = ct_compute_undo_diff(
        {make_text("alpha beta")},
        {make_text("gamma beta")});
    EXPECT_EQ(0, dStart.oldStart);
    EXPECT_EQ(4, dStart.oldEnd);
    EXPECT_EQ(0, dStart.newStart);
    EXPECT_EQ(4, dStart.newEnd);
}

TEST(StateMachineDiffTests, MultibyteUtf8)
{
    const auto d = ct_compute_undo_diff(
        {make_text("héllo wörld")},
        {make_text("héllo 日本語 wörld")});
    EXPECT_EQ(6, d.oldStart);
    EXPECT_EQ(6, d.oldEnd);
    EXPECT_EQ(6, d.newStart);
    EXPECT_EQ(10, d.newEnd);
}

TEST(StateMachineDiffTests, FormattingOnlyChange)
{
    const auto d = ct_compute_undo_diff(
        {make_text("abc def ghi")},
        {make_text("abc "), make_text("def", {{"weight", "heavy"}}), make_text(" ghi")});
    EXPECT_EQ(4, d.oldStart);
    EXPECT_EQ(7, d.oldEnd);
    EXPECT_EQ(4, d.newStart);
    EXPECT_EQ(7, d.newEnd);
}

TEST(StateMachineDiffTests, PreservesUnchangedWidgetsAcrossTextEdit)
{
    // Widget W1 in prefix and W2 in suffix (offset shifted by +4) must stay outside diff range
    const std::vector<CtUndoBufferElement> oldElems{
        make_text("A"),
        make_widget(1, "W1"),
        make_text(" hello "),
        make_widget(9, "W2"),
        make_text("Z")
    };
    const std::vector<CtUndoBufferElement> newElems{
        make_text("A"),
        make_widget(1, "W1"),
        make_text(" hi there "),
        make_widget(12, "W2"),
        make_text("Z")
    };
    const auto d = ct_compute_undo_diff(oldElems, newElems);
    EXPECT_EQ(11, d.oldTotalLen);
    EXPECT_EQ(14, d.newTotalLen);
    // W1 at offset 1 is strictly < oldStart; W2 at offset 9 is strictly >= oldEnd
    EXPECT_LT(1, d.oldStart);
    EXPECT_LE(d.oldEnd, 9);
    EXPECT_EQ(4, d.oldStart); // "A" + W1 + " h"
    EXPECT_EQ(8, d.oldEnd);   // "ello"
    EXPECT_EQ(11, d.newEnd);  // "i there"
}

TEST(StateMachineDiffTests, SingleWidgetReplacedInPlace)
{
    const std::vector<CtUndoBufferElement> oldElems{
        make_text("pre"), make_widget(3, "W1"), make_widget(4, "OLD"), make_widget(5, "W3"), make_text("post")
    };
    const std::vector<CtUndoBufferElement> newElems{
        make_text("pre"), make_widget(3, "W1"), make_widget(4, "NEW"), make_widget(5, "W3"), make_text("post")
    };
    const auto d = ct_compute_undo_diff(oldElems, newElems);
    EXPECT_EQ(4, d.oldStart);
    EXPECT_EQ(5, d.oldEnd);
    EXPECT_EQ(4, d.newStart);
    EXPECT_EQ(5, d.newEnd);
}

TEST(StateMachineDiffTests, WidgetInsertedAndDeleted)
{
    const std::vector<CtUndoBufferElement> withoutW{make_text("ab"), make_text("cd")};
    const std::vector<CtUndoBufferElement> withW{make_text("ab"), make_widget(2, "IMG"), make_text("cd")};

    const auto dIns = ct_compute_undo_diff(withoutW, withW);
    EXPECT_EQ(2, dIns.oldStart);
    EXPECT_EQ(2, dIns.oldEnd);
    EXPECT_EQ(2, dIns.newStart);
    EXPECT_EQ(3, dIns.newEnd);

    const auto dDel = ct_compute_undo_diff(withW, withoutW);
    EXPECT_EQ(2, dDel.oldStart);
    EXPECT_EQ(3, dDel.oldEnd);
    EXPECT_EQ(2, dDel.newStart);
    EXPECT_EQ(2, dDel.newEnd);
}
