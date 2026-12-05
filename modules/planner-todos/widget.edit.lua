-- SPDX-License-Identifier: GPL-2.0-or-later
-- To-dos' settings: the period whose list the widget shows (planner spec 004 FR-017), the current one marked.
return {
  render = function(ctx, props)
    local function row(label, value, meta)
      return { label, meta, selected = (props.period == value), action = ui.set { period = value } }
    end
    return {
      ui.title("Show the to-dos of"),
      ui.list({ row("Today", "day", "this day"), row("This week", "week", "this week"), row("This month", "month", "this month") }),
    }
  end,
}
