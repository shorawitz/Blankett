// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// Field flags, /Ff (PDF 32000-1:2008, tables 221, 226, 228 and 230).
namespace FieldFlags
{
enum : int {
    ReadOnly = 1 << 0,
    Required = 1 << 1,
    NoExport = 1 << 2,
    Multiline = 1 << 12,
    Password = 1 << 13,
    NoToggleToOff = 1 << 14,
    Radio = 1 << 15,
    PushButton = 1 << 16,
    Combo = 1 << 17,
    Edit = 1 << 18,
    Sort = 1 << 19,
    MultiSelect = 1 << 21,
    DoNotScroll = 1 << 23,
    Comb = 1 << 24,
    CommitOnSelChange = 1 << 26,
};
}
