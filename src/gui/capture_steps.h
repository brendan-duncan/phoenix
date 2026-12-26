#pragma once

#include <QString>

class MainWindow;

namespace commands {

/// Plays the steps in \a path on \a window as a person would (tools, clicks
/// and drags on the stage, keys, menu commands, the dialogs they open,
/// timeline cells, panels), for capture-window --steps: to try a lesson's
/// steps with no window on the screen and draw what they leave. One step a
/// line, # for a comment, words with spaces in quotes; stage points are
/// x,y in stage pixels:
///
///   tool <name>                    the toolbox's tool
///   click <x,y> [shift] [ctrl] [alt]
///   drag <x,y> <x,y> [shift] [ctrl] [alt]
///   drag widget:<name>@x,y <x,y> [shift] [ctrl] [alt]
///                                  a drag over a widget, by its own points
///   stroke <x,y> <x,y>... [hold]    a drag through each point; with hold
///                                  the button stays down until release
///   release                        lets go of a held stroke
///   key <keys>                     "F", "Delete", "Ctrl+E", to the stage
///   key widget:<name> <keys>       as typed in that window, shortcuts and all;
///                                  text=<text> types the text
///                                  (or to a pop-up, when one is open)
///   hover widget:<name>@x,y        the pointer over that point of the
///                                  widget, no button down
///   wheel widget:<name> <notches>  the wheel over the widget's middle, away
///                                  from the user for positive; wheel <notches>
///                                  turns it during a held stroke
///   menu <Modify>Deformer>...>     a menu command
///   target <spec>                  clicks a lesson target (frame:Arm:12,
///                                  layer:Tail, widget:..., menu:...);
///                                  widget:<name>@x,y clicks that point
///                                  of the widget
///   goto <frame>                   moves the playhead
///   dialog <label=value>... [picture=<out.png>] [press=<button>]
///                                  answers the next dialog: a spin box or
///                                  field by its row's label, a check box by
///                                  its text (on/off), draws it, then
///                                  presses a button; a swatch pop-up a
///                                  step waits on is drawn, then given
///                                  hex=#RRGGBB or closed
///   check <text> on|off            a check box in a panel
///   combo <panel> <text>           a panel's list, set to the item
///   pick <panel> <n>               clicks the panel's nth picture
///   show <panel>                   opens a panel by its object name
///   script <file.jsfl>             runs a script
///   record <folder> <x,y> <title>   stage recording centered at x,y until EOF
///   cue <instruction>              display an instruction above the stage
///   hold <ticks>                   hold the current stage at 25 ticks/sec
///   inset <panel>                  show a panel during recording
///   playthrough <first> <last>     record a 1-based inclusive frame range
///   capture <out.png> [x,y,w,h]    draws the window, or a part of it
///   grab <widget> <out.png>        draws one panel or widget
///   bones                          prints where armatures' joints show
///   selected [<kind>]              prints what is selected (instance,
///                                  shape, none...); fails unless <kind>
///   points                         prints a boned shape's points and bones
///   expect <text>                  fails unless the last command on the
///                                  undo list starts with the text
///
/// A dialog no step answers is reported and closed. False, with \a error
/// saying which step, when one cannot be done.
bool runCaptureSteps(MainWindow& window, const QString& path, QString& error);

} // namespace commands
