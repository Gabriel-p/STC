# Changelog

Measurements and checks for each version are in the reports under [bench](bench/MILESTONE6.md).

## 0.9.16-alpha · 1 January 2027

- Find and replace only in the selected text: select it, press Ctrl+F or Ctrl+H, and then Alt+L or the `Selection` button. The text it keeps to has a light background. It may be several pieces.
- The tabs of the terminals can be moved: drag one to its new place in the bar, or in the column when they are stacked vertically. A tab that is held lights up. The order comes back after a restart.
- The fields of the find bar and of Find in Files remember the last 20 searches, as in Sublime Text: Up and Down go through them, and the arrow in the field lists them. The same goes for the replacements and for Where. They come back after a restart, and "Clear This List" empties a list.
- An × at the right closes the find bar and Find in Files, as Escape does.
- The find bar keeps its size. Before, its field grew and shrank with the number of matches beside it.
- Shift+Enter in Go to File (Ctrl+P), or Shift+click, opens the file beside the current one.
- "Apply Hard Wrap" (Alt+Q) breaks the long lines of the selected text at the ruler, once. It is in the menu of a right click and in Edit, and works whether Hard Wrap is on for the file or not.
- The bar at the bottom is in order: at the left what only informs, and at the right what you can click, in lighter text and lit up under the pointer. The syntax is in the right corner, as in Sublime Text. `Spaces: 4` and `UTF-8` can be clicked now, to change the indentation and to save with another encoding.
- The bar at the bottom shows `Hard Wrap: 88`, with the column, while it is on for the file. A click on it turns it off.
- Alt+Shift+F2 puts a caret on every line with a bookmark, as Select All Bookmarks in Sublime Text.
- Shift with the arrows, Home and End selects text in the terminal from the cursor, and Ctrl+Shift+Left and Right select by word. In the command being typed, what you type or paste replaces the selection, and Backspace or Delete deletes it. Shift+Up goes on into the output above, to copy it with Ctrl+Shift+C. Programs that read the keys themselves, such as vim, still get them. Shift+Home and Shift+End no longer scroll to the top and the bottom.
- Fixed: a middle click in the terminal pastes the selected text, but the keyboard stayed in the file, so what you typed next replaced the selection there. Now it goes to the terminal, which also scrolls down to the pasted line. Ctrl+Shift+V scrolls down too.
- Fixed: the find bar went on showing the number of matches of the tab before, such as "1 of 2 matches", after going to another tab or pane. It now counts and marks the matches there, as Sublime Text does.
- Fixed: the gear and the buttons beside it at the bottom left had to be clicked near their middle. They now fill the bar from top to bottom and reach the edge of the window.
- Fixed: under Wayland the gear stayed lit after its menu closed.
- Fixed: with several panes, Go to File showed files that were open in another pane there, and left that pane on them. It gets its tab back now, and so does the pane you came from if you choose such a file.
- Fixed: after going to a line, symbol or search result, Up and Down went to the column that the caret had before it.

## 0.9.15-alpha · 31 December 2026

- "Replace" in Find in Files shows what it is about to change: the files, each with a check box, and below them the lines of the chosen one before and after. Take the mark off the files that should stay as they are. Lines that a replacement joins are shown as the one they become. Before, the question showed one match only.
- Bookmarks, as in Sublime Text: Ctrl+F2 puts one on the line of the caret or takes it off, F2 and Shift+F2 go to the next and the previous one, and Ctrl+Shift+F2 clears them all. They are also in the Goto menu. They stay with their lines while you edit, move lines, format or undo, and come back after a restart.
- Tabs side by side for a while, as in Sublime Text: Ctrl+click on a tab shows it beside the current one, and once more takes it away. A click in a text goes to it, and a plain click on a tab shows that one alone. Up to eight fit in a pane, and they come back after a restart. The palette has "Tabs: Show Next Tab Side by Side", "Show Previous Tab Side by Side" and "Show Only This Tab", to which you can give keys.
- A tab whose file was deleted or moved by another program has a red line and a red dot in place of its ×, as in Sublime Text. Closing it asks whether to save the text, and it is kept after a restart. "Save All" does not write such a file again unless you changed its text, so one renamed elsewhere does not come back under its old name. Before, the tab looked as usual, and closing it lost the text without a question.
- Fixed: in Pantheon, STC's icon went from the dock after a file chooser had been open, such as with Ctrl+O or Save As, until the next one.
- "Move to Trash" in the question before deleting has a key, Alt+M.

## 0.9.14-alpha · 30 December 2026

- Fixed: "Delete File" in the side bar opened the next file of the folder in a tab, and the deleted file stayed open. Now its tabs close and nothing else opens. The same goes for the files of a deleted folder. If they have unsaved changes, STC asks first.
- Fixed: a file selected in the side bar that another program deleted also opened the next one.
- Every save now writes the text as it was when you asked for it: "Save All", F5, Ctrl+B, and also for files that STC is still reading after a restart. Before, what you typed right after could go along with it, or Python could run a file before it was saved.
- Fixed: if the last edits of a file could not be recovered after a restart, "Save All", F5 and Ctrl+B wrote the incomplete text over the file. STC asks first now, also at the next starts. If the text cannot be read at all, F5 and Ctrl+B no longer go on at the second try. This came with 0.9.13.
- Fixed: a file that STC may write but no longer read was overwritten without a question, even if another program had changed it. This came with 0.9.13.
- Fixed: "Replace" in Find in Files after a restart never ended if a file was open in a tab that had not been shown yet. "Save All" then went on saving what you typed later. This came with 0.9.13.
- Fixed: Find in Files left out unsaved text that came back with the session until its tab was shown, and `<open files>` left out those tabs.
- Fixed: Quit right after "Save All" did not wait for files that were still being recovered. With `hot_exit=false`, "Save" at the end asked you to open such files first; now they are saved.
- Fixed: a tab could show text that its file did not have, without the mark for unsaved changes, if you saved, undid and typed during a save, or if the file was read again while STC asked about it.
- Fixed: what another program wrote to a file while STC was replacing it got no copy in the local history.
- Fixed: a dialog could open over another one at the end of a search with "Replace".
- Fixed: errors of JSON and YAML stayed after another program corrected the file.
- Fixed: the input of a prompt that you had not sent was lost if Python had ended or did not start again.
- Fixed: Find in Files searched, and "Replace" changed, other folders and files of the same name if "Where" had the full path of one in the project, or one chosen with "Add Folders…" or "Find in Folder…". A full path, or `./src/`, means only that one now, also after `-`. `src/` still means every folder of that name.
- Fixed: Ctrl+B did not save changes in the document's own packages and classes (`.sty`, `.cls`), so the PDF had their old text.
- Fixed: a full-screen program in the terminal, such as gdu or htop, jumped up and down while the terminal was resized. Its last line stays in place now.
- Find: a match out of view now comes to the middle of the window, as in Sublime Text. Before, it stayed at the first or last line. A match already in view does not move the text.
- Find: the bottom bar says "Unable to find …" when the text is not in the file.
- Fixed: the match of an earlier search stayed highlighted in a tab where the next search found nothing.
- Fixed: Escape had to be pressed twice to hide the find bar if the mouse rested on a name, as the first one only closed the card about it, or if Find in Files was open too. Ctrl+F takes the place of that panel now.
- Fixed: "Find in Folder…", "Add Folders…" or the full path of the first folder of a project searched, and "Replace" changed, its other folders too.
- Fixed: if a folder or file named by its place, such as `./src/`, was no longer there, others of the same name were searched. STC says that it is missing now. `./*.py` means only the files at the top.
- Ctrl+U takes back the last Ctrl+D, or another command that adds places to edit: Alt+F3, "Split into Lines", more carets and Ctrl+L.
- Ctrl+D and Alt+F3 work as in Sublime Text. With only a caret, they take its word and then other places where it is a whole word. With text selected, they take that text everywhere, also inside longer words. They ignore case, unless `Aa` is on in the find bar. Alt+F3 selects all at the first press. With several selections it goes by the last one, and the others go. With several carets, the first Ctrl+D selects the word of each.
- Search: the scrollbar shows where the matches are in the whole file while the find bar is open, as in Sublime Text: green lines, and gold ones for those selected. Large files are searched to the end in the background. Up to now only the first matches were marked and counted, and none in files over 8 MB; the limits are now a million matches and 64 MB.
- Search: every selected match is filled in gold, not only the one that the find bar is at. The matches in the minimap are green, so gold always means selected.
- Search: Ctrl+D and Alt+F3 put their word into an open find bar, and the count follows the selection and what you type in the file.
- Ctrl+Shift+D leaves the caret or the selection in the second copy, as in Sublime Text.
- New option `save_all_on_run` under `[Python]`. As before, F5 and F4 save every changed file first. With `false`, F5 saves only the file that it runs, and F4 saves nothing.
- YAML: repeated keys are also noticed when they start with a digit, such as `123abc` and `"123abc"`.
- F5 and Ctrl+B during a replacement in files say that they do not run, as some files still have their old text.

## 0.9.13-alpha · 29 December 2026

- Fixed: after a restart, "Save All", F5 and Ctrl+B left out unsaved changes in tabs that had not been shown yet, so Python and LaTeX could use the old text without a word. They load those tabs first now, and ask if the file has changed too.
- Fixed: F9 after a restart did not run the code until the tab of the prompt was shown, such as when you closed the file. Python starts at once now. This came with 0.9.12.
- Fixed: a change by another program was not seen, and could be overwritten, if the text had the same size and the program put the file's time back.
- Fixed: Hard Wrap could break lines inside a text in quotes that begin like a comment: in f-strings of Python 3.12, in JavaScript between backquotes, and in the text blocks of YAML. Since 0.9.12 also in what you paste. Only comments and docstrings are broken now.
- Fixed: a save could delete old versions from the local history after 30 days though `local_history_days` was higher, even if you cancelled it. This came with 0.9.11.
- Fixed: after the local history could not keep a version, the next save did not keep it either. This came with 0.9.11.
- Fixed: "Save All" while "Replace" in Find in Files was still changing files saved only those changed so far. The others are saved now once they are done.
- Python tabs also keep, for the next start, a command that was sent just before you quit, the input you had not sent yet, and the end of a very long line. This was missing in 0.9.12.
- Fixed: after Save As with another ending, F8 still listed the problems of the old kind of file. Language servers were told that the new file was closed, and not the old one.
- JSON and YAML: each line of a `.jsonl` file is checked by itself, the same key written with `\u0061` and `a` is noticed, endings in capitals work, and the YAML keys `1` and `"1"` are no longer taken for the same. One text with many errors no longer goes past the limit of 200.

## 0.9.12-alpha · 29 December 2026

- JSON, YAML, JavaScript, TypeScript, HTML and CSS are highlighted, with the scripts and style sheets inside HTML pages. Their blocks fold, Ctrl+/ comments their lines, and a new line after an opening bracket, or after a key of YAML, goes further in. In React files (JSX) the parts that look like HTML have few colours.
- Errors in JSON and YAML are underlined as you type, such as a missing comma, wrong indentation or a repeated key. F8 lists them. `check_errors=false` under `[JSON]` or `[YAML]` turns this off.
- "Set Up Language Servers…" knows those for JSON, HTML and CSS.
- Python tabs come back with their text when STC starts again. Nothing runs again by itself. A prompt gets a new Python below its old text.
- Hard Wrap also breaks the lines of text you paste while it is on, and of a Copilot suggestion you take whole.
- Fixed: a Python tab stopped following the output if long lines were wrapped, or if a panel, a scroll bar or a smaller window took some of its height. It now follows until you scroll up, and again once you are back at the end.

## 0.9.11-alpha · 29 December 2026

- Fixed: a preview in Go to File or in the side bar could give a file the tab of another one that was gone, also if you left it with Escape. "Save All" could then write your unsaved changes over the wrong file. This came with 0.9.10. A preview changes no tab now, and a tab goes along with a moved file only if the file still has the same text. If the tab has unsaved changes, STC asks first.
- Fixed: the local history did not keep what another program had written to a file since STC last saved it, when you then saved the file, chose "Overwrite", or replaced it with Save As.
- Fixed: "Replace" in Find in Files froze the window while it opened hundreds of files, longer since 0.9.10. The window answers meanwhile now.
- Fixed: opening hundreds of files at once took longer since 0.9.10.
- Fixed: the recent projects could vanish when the side bar was hidden and shown again, if many projects were gone. This came with 0.9.10.
- Fixed: the message after a save said that newer text was not saved, also if you had undone it.

## 0.9.10-alpha · 28 December 2026

- Fixed: STC could show another file than the one you opened. After `git checkout` or another program had deleted an open file and made a new one, the new one could open as the old one, with the old text, and what you typed was saved under the old name.
- Fixed: if another program moved or renamed an open file, what you typed or replaced was saved under the old name. When you open the file by its new name, its tab takes that name now, with your changes, and STC says so.
- Fixed: "Replace" in Find in Files could change another hard link than the one that was found.
- Fixed: the local history did not keep the text from before the first save if the file was last changed more than 30 days ago. The days count from when the copy is made now.
- Fixed: F5 and Ctrl+B could use text that the tab did not show, if the file changed while STC was reading another one.
- Fixed: after "Restore" of a version with other line endings, Enter and pasting still added the present kind.
- Fixed: a Ctrl+S that waited for Save As also saved what you typed after it, if Save As failed. This came with 0.9.9.
- Thousands of recent projects that are gone no longer delay typing after a return to the window.

## 0.9.9-alpha · 28 December 2026

- Fixed: STC could stop responding if you saved a file in one tab while Save As was replacing it from another. This came with 0.9.8. That save waits now. If Save As succeeds, what you typed stays in an untitled tab. If it fails, your save goes on.
- Fixed: Ctrl+B built the document of the tab you went to while changed files were being read. It builds the one that was in front when you pressed it. This came with 0.9.8.
- Fixed: F5 and Ctrl+B during Save As used the old name of the file. They wait for the new one. If the file was closed or not saved, STC says that nothing was run or built.
- Fixed: F5 could run text that its tab did not show, if the file was made after its tab was opened, if the tab was a read-only preview, or if the file changed while another tab was being saved. STC looks at the disk again after the saves.
- Fixed: Save As through a symbolic link with another name did not see that the file was open in a tab.
- Fixed: typing was late after a return to a window without a folder, if there had been a thousand projects or more. This came with 0.9.8.

## 0.9.8-alpha · 28 December 2026

- Fixed: Save As over a file that is open in another tab left two tabs with different texts for that file, and F5 could run the one that was not shown. The other tab goes now, or shows the saved text if it is in another pane. If it has unsaved changes, STC saves nothing and shows you that tab.
- Fixed: if a file was changed from outside while you stayed in STC, for example by a command in its terminal, and its folder was not open in the side bar, F5 ran the new text while the tab showed the old one. F5 and the LaTeX build look at the disk first now, and the tab shows what they use. STC also looks when you leave its terminal.
- The side bar refuses to rename a file to the name of one that is still open in a tab.
- Fixed: after "Project: Save Project As…" the side bar still offered the project that the window showed. The list of recent projects follows the project now, and other windows bring theirs up to date when you go to them.
- The recent projects and folders scroll. A full list made the window at least 761 pixels high, too much for small screens.
- Paste and Indent on thousands of blank lines is much faster. 8,000 took about 3 s and take about a tenth of a second.

## 0.9.7-alpha · 28 December 2026

- The side bar lists recent projects in every window without a folder again, also in new projects and in saved ones. The list is called "Open a recent project" now, so that it does not look like a part of the project.

## 0.9.6-alpha · 28 December 2026

- "Project: New Project" opens a window with nothing in it. Its side bar listed your recent projects, which looked like a part of the new one. Only the plain window lists them now. "Project: Open Recent Project…" has them everywhere.
- Fixed: "Save with Encoding" while a save waited for Ruff wrote the unformatted text over the formatted one. That save takes the new encoding now. This came with 0.9.5.
- Fixed: after Undo of a change of the line endings, Enter and pasting still added the other kind, which gave a file with both. Undo, Redo and the text that comes back after a crash have the right one now.
- Fixed: "Paste from History" pasted the whole text at every place if the copy had an empty last part, or parts of several lines. Each place gets its part, as right after the copy.
- Fixed: Alt+F3 could change parts of other words because of a Ctrl+D made before the text was edited.
- Alt+F3 needs no more memory to say that there are too many places. In 0.9.5 it took about 90 MB for 2.4 million.
- Paste and Indent at thousands of places is much faster. 20,000 took 2.7 s and take about half a second.

## 0.9.5-alpha · 28 December 2026

- Fixed: pasting over selections that touch each other lost their places. As many parts as selections are pasted one to each, and not the whole clipboard to all of them. This could fill a file with copies.
- Fixed: "Save with Encoding" during a save changed the encoding shown but not the file, until the next save. The file is now written again with it. If you cancel at a question, or the file cannot be written, it keeps the encoding that it had. Before, the next Ctrl+S wrote the one you had cancelled.
- Fixed: Alt+F3 dropped other selections that only touched a match, as "Bar" in "fooBar".
- Fixed: whether Alt+F3 and Ctrl+D look for whole words could depend on an earlier Ctrl+D when several selections were made in another way, as with "Split into Lines". The main selection decides now.
- STC asks about all the places there will be before Alt+F3 makes more than 20,000. It counted only the new ones.
- Expand Selection at thousands of places is much faster. 8,000 took about 2 s and take a few hundredths of a second.
- Scrolling takes about a fifth less work of the processor with three panes on a full screen. The minimap is kept as a picture and moved, where it was drawn anew in each frame.
- The panel with the terminals and the messages has its place from the first frame on. It came about a tenth of a second later, and the text moved.

## 0.9.4-alpha · 28 December 2026

- If a project file is not found, STC opens an empty window, without files or folders, and says so. At the start it showed the files and folder of the plain window instead, a file given to `stc` or opened from the desktop gave no window at all, and one that went away while a list of projects was open came up as a new text file.
- Fixed: after "Discard" in "File: Revert to Disk Version", Save, Save All, Run and the LaTeX build could still write the discarded text to the disk while a large file was being read again. Nothing saves that text now. Run and Build wait until the file is read and then use what is on the disk. If you typed meanwhile, your text stays unsaved and they do not start.
- Fixed: Alt+F3 and Ctrl+D also took parts of longer words when a whole word was selected with a double click, or when the first press had selected it. They now take the occurrences that are outlined. Select a part of a word to find it everywhere.
- Fixed: copying several selections left out those on empty lines, so that pasting at as many carets gave each of them the whole clipboard. An empty line is now a part like the others.
- Alt+F3 is much faster with thousands of matches, and the text stays where it is. 20,000 took 4 to 6 s and take a few hundredths of a second.

## 0.9.3-alpha · 28 December 2026

- Fixed: when Quit saved several files, what you typed after choosing "Save" in a file still waiting for its turn was saved too, even after Cancel. Each file is now saved as it was when you answered, and STC asks again about newer text. Cancel also drops the saves that have not begun.
- Fixed: Quit or Close Tab right after "File: Revert to Disk Version" could bring the discarded text back at the next start, or ask about it. They now wait until the file is read again. Cancel at the question of Revert ends them too.
- Fixed: Revert Change could not go back to the opened text if you typed right after "Save As…" from a file in a git repository, or if git stopped knowing the file after your first change.
- Keys at thousands of carets in one long line are much faster: 10,000 took 3 to 8 s and take about a quarter of a second or less.
- Selecting thousands of matches is as fast when some of them touch. One such pair near the start of a file made 50,000 matches take 9 s.

## 0.9.2-alpha · 27 December 2026

- Typing, deleting, pasting and undoing at thousands of carets is much faster. A key at 20,000 carets took up to 5 s and takes about a quarter of a second or less. Selecting that many places is about five times as fast. STC asks first above 20,000 places, where it was 5,000.
- Fixed: Quit with "Save" could show two "Save As" windows for the same new text, and left one behind. What Quit, Close Tab, "Save As…" and "Revert to Disk Version" wait for is now done one step at a time, with one dialog at a time, and Cancel ends all of it.
- Fixed: Cancel in the question of a tab that closes after a save still quit STC when Quit had been asked for too.
- "Save As…" is no longer lost while a tab is saved because you closed it with "Save".
- "File: Revert to Disk Version" during a save asks once that save has ended. It asked at once and then kept the text without a word.
- Fixed: in files that git does not know, Revert Change and the marks of changed lines could take what another program wrote for the text that you had opened. That text is now kept from your first change on, and compressed, so that the marks of large files need much less memory.
- A jump from the PDF that arrives in parts goes to the right line.

## 0.9.1-alpha · 27 December 2026

- Fixed: Ctrl+S during a save, as of a large file or while Ruff formats, could also save what you typed after it. Each save now writes the text as it was when you asked for it, and newer text stays unsaved. Several of them during one save become one, with the text of the last. The same goes for the text that replaces a file after a question, as when it changed on the disk.
- Fixed: replacing one match of a regular expression at a time gives the same as Replace All where a group depends on what is before the match, as in `(\w+)=\K\d+|\d+`. It could delete the match. It also goes through matches that start where an empty one is.
- Fixed: "Select All Matches" (Alt+Enter in the find bar) could end STC when memory ran out with millions of matches. They are counted before any is selected, and more than 50,000 places are not taken, here or with Alt+F3 and "Split into Lines".
- Fixed: closing a tab while Ctrl+S waited for Ruff, and choosing "Don't Save" for the newer text, also dropped that save. The tab now closes once the save has ended, and stays if it fails.
- The marks of changed lines left of the line numbers stay after saving also in files that git does not know, until the file is opened again. They went with each save. Revert Change and the old text of a change go back to the opened version too.
- Alt+Enter says how many empty matches it left out. If the pattern is too slow in some part of the text, it selects nothing and says so, where it selected the matches before that part.
- Undo stops at the text of each Ctrl+S, also when you typed on without a pause.
- "Save As…" during a save opens once that save ends, and before STC closes the tab or quits. Nothing came of it before. Cancelling it, also when Quit asks for the name of a new file, cancels the quit. That stayed pending, and the next save asked again.
- A jump from the PDF in Okular from Flatpak is no longer lost when the computer is busy.
- When you type on while a save waits for Ruff, the message says so and no longer blames Ruff, and the settings for blanks at line ends and for the last line end apply to what is saved.
- "File: Local History…" tells the version of now from others also in files over 2 MiB and in those with a byte order mark.
- If the text from before the first save cannot be read for the local history, STC says so.

## 0.9.0-alpha · 27 December 2026

- Fixed: `\x00` in the replacement of a regular expression, in the find bar, wrote a file that STC then refused to open, and could put letters from elsewhere in memory into it. It is now refused in both searches.
- Fixed: a save while Ruff was starting could take in what was typed after Ctrl+S. It now saves the text as it was then, and the newer text stays unsaved.
- Replace in Find in Files searches a file again if it changed since the search, and replaces only what still matches. It looked at the letters of the match, but not at what the pattern asks of the text around it.
- Replace All checks first that there is memory for it. Without it, STC says so and nothing changes; it used to end.
- The count in the find bar, Enter and Replace All go through the same matches, also with expressions that can match nothing, such as `^|foo`. Find in Files says when it leaves out empty matches.
- Replacing one match at a time works when the pattern takes in the line before, as `abc\n\Kdef` does.
- STC asks before it edits in more than 5,000 places at once ("Find All", Alt+F3 and "Split into Lines"), where each key can take seconds.
- The first jump to the end of a large file no longer stops STC: the minimap gets its colours over several frames.
- When the local history cannot keep a copy of a saved file, STC says so and why, once until it works again.
- Files with the longest names that a disk takes (238 to 255 bytes) can be saved, and a named pipe is refused at once.
- A language server that stops reading is ended also while you do not type, and at most 256 MiB wait for one that reads slowly. If a file's whole text is still waiting right before a newer one, only the newer is sent.

## 0.8.9-alpha · 27 December 2026

- Fixed: a regular expression in the find bar could end STC in a line of some 10,000 letters or more. The find bar now has the engine of Find in Files (PCRE2), with a limit of time and memory. "Pattern too slow" says when one was given up.
- Both searches read an expression in the same way. In the find bar this is new: a match may cross lines (`\n` finds the end of one, and `\s` and `[^x]` go over it), "Whole words" counts, and `(?<=…)` looks behind.
- Replace with regular expressions takes the matches of the text as it was. `^ ` replaced by nothing removes one space from each line; it removed all of them. Replacing one match at a time works when the pattern looks at what follows it, as `foo(?=bar)` does.
- In the replacement, `\g<name>`, groups over 9 and changes of case (`\U`, `\u`) work in the find bar too. A backslash that means nothing, as in `\section`, is refused and nothing changes; type `\\section`.
- Enter and Shift+Enter go on from an empty match, such as `^$`, where they stayed.
- Find in Files stops in the middle of a slow file, and says what is wrong with a pattern and where, always in English.
- Replacing 50,000 matches of an expression takes less than half the time.
- Find in Files is no longer slow when a file has a very long line with many matches, as in a compact JSON file: 80,000 matches in one line take 50 ms, not minutes.
- "Unsaved text not kept" stays in the bottom bar while STC cannot keep a copy of unsaved text, as with a full disk. It tells why, and STC tries again every 15 seconds.
- When there is no memory for a save or for that copy, STC says so and the text stays open and unsaved. It used to close. The same goes for listing a project.
- The first save of a new file no longer replaces one that another program made at that moment. STC asks.
- A language server that stops reading, or Copilot's, is started again once 64 MiB wait for it and it has read nothing for 10 seconds. What waited grew without a limit.
- Fixed: the list of names could log a GTK warning about its scroll bar when it opened.

## 0.8.8-alpha · 27 December 2026

- GitHub Copilot suggests how to go on, in grey at the caret, when typing pauses, in every kind of file. Tab takes the suggestion, Ctrl+Right its next word, and Escape hides it. Typing what it says goes on with it. Alt+Enter asks at any moment, and again for the next suggestion if there are several.
- It is off until you turn it on with "Copilot…" in the Tools menu, which says what is sent to GitHub, downloads GitHub's own server for it (about 150 MB) and signs in through your browser. The same list turns it off for one project, has it suggest only when asked, updates its server, signs out, and removes it all.
- "Copilot…", with dots, at the bottom means that it is thinking. Files that usually hold passwords or keys, such as `.env` or those in `~/.ssh`, and STC's own settings are kept from it.
- The panel with the terminal keeps its height from one start to the next. If the window got its size late, as a maximized one may, the panel took the difference and that was remembered. Panes also lost some pixels at each start.
- While the list of names is open too, Tab takes the suggestion and Enter the name, until the arrows choose in the list.
- Undo during a save, or later back to before it when you had typed on, could show a tab as saved with other text than the file. It is now marked as changed.
- If the folder for unsaved text cannot be used, STC says so when it starts and asks before closing. It used to close without a word, and the unsaved text was lost.
- Unsaved text of the last session that cannot be taken over, as on a full disk, stays where it is for the next start. Part or all of it could be deleted.
- Edits made after a recovery are kept also when the file they went to can no longer be written.
- Replace in Find in Files writes the replacement exactly as typed. A backslash in it was read as a code, even without regular expressions: `\section` deleted the matches, `\usepackage` wrote `Sepackage` and `\textbf` a tab and `extbf`. With regular expressions on, a replacement that is not valid is refused, and the question before replacing shows what one of the matches becomes.
- Find in Files says when a pattern was too hard for a file or a file could not be read. After the first, nothing is replaced.
- Unsaved text of the last session is no longer lost if STC is stopped while it takes it over, or if its last edits cannot be read then. Edits in a damaged file are reported, and the file is kept in `~/.local/state/stc/damaged`.
- An STC that cannot tell whether another one still runs leaves its unsaved text alone.
- A file that was refused for lack of memory stayed open inside STC, and lack of memory during Find in Files closed STC.
- A save removed old files beside yours whose names only began like STC's temporary ones, such as `.draft.txt.stc-backup`.
- A file for which there is not enough memory gives a message instead of an empty tab.

## 0.8.7-alpha · 26 December 2026

- STC works with any language server that speaks LSP over its standard input and output, not only ty, Pyright and Ruff: problems, completion, documentation, arguments, definitions, references, corrections and formatting for LaTeX with texlab, C and C++ with clangd, Fortran with fortls and others. "Set Up Language Servers…", in Tools > Language Servers, adds the most used ones to your settings, and a `[server NAME]` section adds any other. None runs until you do. In LaTeX, STC's own lists, definitions and previews come first.
- "Find References", "Format File", "Restart Language Servers" and "Show Language Server Log" are for every kind of file with a server, so their names no longer begin with "Python:".
- The height of the panel below the editors, with the terminal, the messages or a build, is remembered with the project or session.
- If the messages were open beside the terminal, both come back, divided as you left them. Messages that are hidden and shown again also keep their part of the width.
- The README says why STC uses GTK 3.

## 0.8.6-alpha · 26 December 2026

- Ctrl+C in a tab that runs Python interrupts it when nothing is selected, as in a terminal. With text selected it still copies. The menu entry is now "Interrupt (Ctrl+C)".
- The menu of a terminal's tab has "Change Name…", for a name that stays instead of the folder and program, and "Close All Tabs", which asks once if programs still run.
- Terminals come back with their project, or with the last session of the plain window: their tabs, folders and names, and whether they were shown. Their programs and output do not. A shell starts when its tab is first in front, so opening a project does not wait for them.
- The messages open at the right of the terminal, in half of its space. Without a terminal they have all of it, as before.
- Keys typed at the very moment a hidden terminal was shown could be lost.

## 0.8.5-alpha · 26 December 2026

- A search shows its matches as Sublime Text does: the one it is at is filled in yellow with dark letters, and the others have a line in teal around them.
- View > Minimap is for one tab, as Word Wrap is, and is remembered with it. `minimap=false` in the settings opens files without one, all of them or those of one kind.
- The tabs of the terminals can be in a column at the left: right-click the bar with the tabs and choose "Stack Tabs Vertically", or set `vertical_tabs=true` under `[terminal]`. A right click on a tab has its own menu.
- "New Terminal Here" in a terminal's menu is now "Duplicate".
- Tabs that run Python have line numbers. In their menu, "Interrupt Python" is now "Interrupt (like Ctrl+C)" and "Stop Python" is "End Python Process".
- "Stop trusting this project", in the list of interpreters, is now "Stop using this project's own tools", and says what is used instead.
- The About window has a link to the source.

## 0.8.4-alpha · 26 December 2026

- Settings files from before 0.7.9 still called the theme `dark` or `light`, names that no list shows. STC now writes `Mariana` or `Solarized Light` in their place when it starts.
- In the command palette and the other lists, one step past the last row goes to the first and the reverse, and Home and End go to the first and the last row.
- The branch at the bottom comes and goes with the tab. How many files have changes follows as soon as git has counted them, also after a commit or a checkout in a terminal, without leaving the window.
- The title of the window has the full path of the file.
- The counts of lines, words and characters are on the right, before the misspelled words, and stay there while a message shows, if there is room for both.
- Text selected by a search could not be read once another program had the desktop's selection, since a light grey was painted behind it. It now has the selection's own colour, and the other matches have a fainter fill and a clearer outline.
- Ctrl+T hides the terminal wherever the caret is, not only from inside it.
- The descriptions at the right of a list use the room that is free, so that fewer are cut.
- "REPL" is now "Python" wherever it was shown: tabs are called `Python` and `Python >>`, and the commands "New Prompt", "Interrupt", "Stop" and "Clear Output". Typing "repl" in the command palette still finds them, and the names of settings and commands in the settings file are the same.

## 0.8.3-alpha · 24 December 2026

- **Go to Symbol in Project** (Ctrl+Shift+R) lists every function, class, section, label and bibliography entry of the project.
- **Folding.** Functions, classes, sections, environments and the parts under a title can be folded with the arrows beside the line numbers or with Ctrl+Shift+[ and Ctrl+Shift+]. "View: Fold All" leaves an outline of the file. Folds are remembered. See [Folding](docs/GUIDE.md#folding).
- **What a line was before.** A click on the mark of a changed line, or Ctrl+K Ctrl+/, shows the old text above the new one, and "Changes: Revert Change" (Ctrl+K Ctrl+Z) brings back that change alone. "Git: Who Changed This Line" (Ctrl+K Ctrl+G) names the last commit that touched it. See [Git and changes](docs/GUIDE.md#git-and-changes).
- **Local history.** STC keeps a copy of a file at every save, for 30 days. "File: Local History…" lists them, opens one beside the file or restores it. `local_history=false` under `[files]` turns it off.
- **Expand Selection** (Ctrl+Shift+A) selects the word, then the string, the brackets, the statement, the block and the function around it. Ctrl+Alt+Shift+A goes back.
- **Paste and Indent** (Ctrl+Shift+V) pastes code at the level of the place it goes to, and **Paste from History** (Ctrl+K Ctrl+V) lists the last 25 texts copied in STC.
- **Python cells.** F9 runs the selection, the `# %%` cell or the statement at the caret in a prompt, which keeps its variables. Shift+F9 also goes on to the next cell. See [Running Python](docs/GUIDE.md#running-python).
- **Citations.** "LaTeX: Add Citation" (Ctrl+K Ctrl+C) takes a DOI, an arXiv number or an ADS code, adds its entry to the document's bibliography and cites it at the caret. ADS needs a token, `ads_token` under `[LaTeX]`.
- **Previews.** Rest the pointer on a formula or an `\includegraphics` and a card shows how it will look. Figures in Markdown and reStructuredText show too. Ctrl+K Ctrl+I does the same at the caret.

## 0.8.2-alpha · 24 December 2026

- Edit > Hard Wrap breaks long lines at the ruler as you type, for the tab where you turn it on. If text is selected at that moment, its long lines are broken at once. Only lines past the ruler change. In Python that is comments and docstrings, never code; titles, tables, code blocks and `verbatim` stay whole. See [Long lines](docs/GUIDE.md#long-lines).
- `settings-default.ini` describes every setting, and says at its top, with an example, that most settings of the editor can be set for one kind of file only. New `settings-user.ini` files say so too.
- View > Word Wrap shows whether the tab has it.
- Ctrl+T shows and hides the terminal, as Ctrl+\` does. Until now it swapped two lines in the editor.
- Keys that the settings do not list no longer edit the text. Besides Ctrl+T, Ctrl+U made text lower case, for which there is Ctrl+K Ctrl+L.
- Text copied from several selections, such as those of Ctrl+D or Alt+F3, is pasted with each on a line of its own, in the order they have in the file. Before, they were joined in a single line. Pasted at as many carets, each gets its own part, as in Sublime Text; so do the lines of any text when there are as many carets as lines.
- The blue line below the tab in front is as thick as the orange one of a tab with unsaved changes.
- The README says what comes with STC and what needs installing.

## 0.8.1-alpha · 24 December 2026

- The terminal suggests the rest of a command as you type it, from those typed before in STC's terminals and in your shell's history, first those from the same folder. Right or End takes it, and Ctrl+Right takes one word. Lines that begin with a space, passwords and what is typed into programs are not remembered. "Terminal: Forget Remembered Commands" deletes STC's list, and `suggest_commands=false` under `[terminal]` turns it off.
- "View: Show Messages" lists what STC said at the bottom, where it goes away after some seconds, and what ty, Ruff and LaTeX builds did, with the time and with problems in red. A click on a message at the bottom opens the list.
- A button beside the gear shows and hides the terminal.
- The terminal, the build output and the messages are beside the side bar and no longer below it.
- The foot of the side bar also shows how full the disk is that has the project, or the home folder.
- The build output follows a change of theme or zoom, and its scroll bar has the theme's colours.
- The README named an older version. The tests compare it now.

## 0.8.0-alpha · 24 December 2026

- A terminal below the editors. "View: Show Terminal", Ctrl+\` or the View menu opens it in the project's folder that has the file being edited, or else in the file's own; from inside, Ctrl+\` hides it again and what runs in it goes on. It can hold several, in tabs. "Open Terminal Here", in the right-click menus of the side bar, of tabs and of the text, opens one in the file's folder. It needs the VTE library, which Ubuntu's desktop has.
- A new tab has the light page of text files, as it is one until you give it another syntax.
- In Mariana, the default theme, the page of Markdown and `.txt` files is nearly white, `#fcfdfd`.
- The bottom of the window shows how many lines, words and characters the file has, and after them the line and column of the caret, in place of the two keyboard shortcuts it named. A message takes the place of the counts for some seconds.
- The line endings are no longer named at the bottom ("LF"). View > Line Endings marks those of the file.

## 0.7.10-alpha · 23 December 2026

- Fourteen more themes: Catppuccin (Mocha, Macchiato, Frappe and Latte), Dracula, Gruvbox Dark and Light, Monokai, Nord, One Dark and Light, Solarized Dark, and Tokyo Night and its light one. "UI: Select Theme" shows them. In the dark ones Markdown and `.txt` files keep a light page, in the colours of the theme's light relative.
- "UI: Switch between Dark and Light Theme" stays within a family: from Gruvbox Dark it goes to Gruvbox Light.
- A file opened from the file manager or a terminal while STC is closed opens in the project shown last, beside its tabs, as in Sublime Text. Before, it opened in a plain window. `stc --no-project` still does that.
- With several panes, those that are not selected look so, as in Sublime Text: their tab bars are darker, the light pages of Markdown and `.txt` files are clearly darker, and dark pages are a trace lighter.
- The right-click menu has CSV only in `.csv` files and their kin (`.tsv`, `.tab`, `.psv`, `.ecsv`), and in tabs that you turned into tables yourself. For other text files the commands are in Tools > CSV and in the palette.

## 0.7.9-alpha · 23 December 2026

- Themes are files in `~/.config/stc/themes/`, which you can change, copy and add to. A change shows as soon as the file is saved.
- "UI: Select Theme" lists the themes and shows each one on the window while you choose, as in Sublime Text. The setting `theme` takes a theme's name; `dark` and `light` still work. The commands `theme_dark` and `theme_light` are gone.
- A right click on a misspelled word lists the suggestions, "Add … to Dictionary" and "Ignore …" in the menu itself.
- Added and ignored words are kept in your settings, as `added_words` and `ignored_words`, for every dictionary and every window. The words in `dictionary.txt` still count.
- A right click on a web address offers "Open" with the address, in files and in REPL tabs.
- A file opened from the file manager or a terminal goes to the selected pane of the window used last, also if that is a project's window. `stc --in-project` sends it to the project that has its folder, as before.
- `.txt` files have the light page of Markdown.
- The line under the places where a name is used is green.
- More space above the processor and memory use in the side bar.
- `src/project/linediff.cpp`, which finds the changed lines and is based on git's xdiff, is now under the LGPL 2.1 or later, as xdiff is. The rest of STC stays under the MIT License.

## 0.7.8-alpha · 23 December 2026

- Changes to `pyproject.toml`, `ruff.toml`, `ty.toml` and `pyrightconfig.json` reach the language servers by themselves, without a restart.
- With the caret on a name in Python code, every place where that name is used is underlined, as in Sublime Text. ty tells apart equal names that mean different things. `underline_names=false` turns it off.
- REPL tabs have a minimap.
- The titles in the side bar are bold, with more space above FOLDERS.
- The README, the About dialog and THIRD_PARTY.txt name all the projects STC uses or is modelled on, among them Rainbow CSV, Origami, pythonREPL, git's line comparison and fzf.
- Fixed: text typed in the moment while a file was read again, after another program had changed it, could be lost.
- Fixed: restarting the language servers while a save waited for Ruff left the file unable to save again.
- Fixed: a regular expression that is not valid now says so, in the find bar and in Replace All.
- Fixed: search highlights stayed in tabs left while the find bar was open.
- Fixed: F6 did nothing after a build with warnings if its output had never been shown.
- Fixed: "Find: Cancel Find in Files" did not cancel a search that waited for the list of files, and Replace in Files gave no summary if one of the files could not be opened.
- Fixed: very large line numbers on the command line or in a TeX log, and `~` as the command of a tool in the settings, could close STC.

## 0.7.7-alpha · 23 December 2026

- A light theme, Solarized Light, beside the dark one. Preferences > Theme switches between them in every open window at once; the setting is `theme`.
- reStructuredText is highlighted: titles, directives, roles, links, tables and the code in its blocks. Its prose is checked for spelling without the markup.
- Open files that are in none of the folders are listed at the top of the side bar, under the number of their pane, and the one being edited is selected there.
- A right click on the empty part of a pane's tab bar opens the menu of View > Layout for that pane.
- The right-click menu of a tab is that of Sublime Text: it closes the tabs to the right, the unmodified ones or those whose file was deleted, and Split View shows the file in a second pane.
- Panes are called panes everywhere; some menus and commands said groups. The names of commands in your key bindings stay the same.
- "Build Output" moved from the View menu to Tools > LaTeX, where it belongs. The Project menu no longer has "Reveal File in Side Bar" and "Focus Side Bar", as the side bar follows the file by itself.

## 0.7.6-alpha · 23 December 2026

- Resting the pointer on a problem shows its fixes as links, such as Ruff's "Organize imports" and "Disable for this line". A click makes the change, and Ctrl+Z undoes it in one step.
- STC checks for key bindings that conflict. In your settings, a line whose keys another command has is underlined in orange, and a message says which command loses them. You can still save it. The menus and the command palette no longer show keys that another command took.
- The settings window has the minimap, and it closes with the last window of the editor. It asks first if your changes are not saved.
- The button for the side bar is now at the bottom left and the gear to its right. With the side bar on the right, the gear is at the left and the button at the right end.
- Fixed: the scroll bar of the side bar covered part of the marks of changed files.
- Fixed: the marks beside changed lines could split one rewritten paragraph into many small pieces. They now follow `git diff`, as Sublime Text's do.

## 0.7.5-alpha · 23 December 2026

- The settings open in one window of their own, with the defaults on the left and your file on the right, without a side bar. What you save there holds in every open window at once. `stc --settings` opens it too.
- The defaults no longer list the keys that every program has, such as Ctrl+S and Ctrl+Z. They are built in. If you give a command keys that another one has by default, yours win.
- The side bar marks files: an orange dot for unsaved changes, M for changes that are not committed and N for new files. A closed folder shows a dot when it holds any.
- A + above the folders in the side bar adds one to the project.
- With the side bar on the right, the button that hides it is at the right too.
- Starting STC without files opens the project shown last. "Project: Close Project" and `stc --no-project` go to the plain window.
- Fixed: messages at the bottom, such as that of "New Project", stayed until the next one. They go after some seconds.

## 0.7.4-alpha · 22 December 2026

- The menu bar is gone. The gear button at the bottom left, or F10, opens one menu with everything, each command once. Settings and Key Bindings are under Preferences.
- A button beside the gear hides and shows the side bar.
- The spelling is checked in plain text, Markdown and the comments and docstrings of Python as well as in LaTeX, in English and Spanish at once. Both dictionaries come with STC. The number of misspelled words shows at the bottom; a click on it or Ctrl+F6 goes to the next one.
- "Spelling: Choose Dictionaries…" turns dictionaries on and off, and "Spelling: Add Dictionary…" adds any Hunspell one, such as those for Sublime Text. The settings are `spell_check` and `dictionaries`, for every file or per language; the earlier `spellcheck` and `spell_language` of `[LaTeX]` still work.
- The git branch of the file and the number of files with changes that are not committed show at the bottom (`show_status` under `[git]`). A click runs `click_command`, which is empty at first; `smerge {repo}` opens Sublime Merge.
- "Project: New Project" opens an empty window. `stc --new-project` does the same.
- DejaVu Sans Mono is the default font and comes with STC, in place of JetBrains Mono. To keep that one, install it and set `font_face=JetBrains Mono`.
- `settings.ini` is now called `settings-user.ini`. The first start renames it.
- Spelling needs the Hunspell library and no longer Enchant.

## 0.7.3-alpha · 22 December 2026

- Projects: "Project: Save Project As…" keeps the folders, tabs, panes, carets and side bar of a window in one file, `NAME.project.stc`, wherever you choose. STC keeps the file up to date.
- Each project opens in a window of its own, and several can be open at once, beside the plain window. Opening a project that is already open shows its window.
- Projects open from the command line, the Project menu, the side bar, Go to File, a file dropped on STC and, once installed, a double click in the file manager. "Project: Open Recent Project…" lists earlier ones.
- `stc file` and a jump back from the PDF go to the open project that has the file's folder.
- Unsaved text is kept for each project apart, and a crash ends one window only.
- Fixed: a hidden side bar came back at the next start when a second folder had been added.

## 0.7.2-alpha · 22 December 2026

- Typing a call shows its arguments, with the current one highlighted (`show_signatures`). The completion list shows the kind of each name and, beside it, the type and documentation of the selected one.
- Completion also works while ty is starting, without it and in unsaved files, from the words of the open files.
- Settings are in two files, as in Sublime Text: `settings-default.ini`, for reference, and `settings.ini`, with only what you change. Your file is reduced to your changes at the first start and kept as `settings.ini.bak`.
- A `settings.ini` with errors is not saved, and a window says what is wrong. Errors that another program wrote are told at the start.
- Alt+- goes back to where the caret was before, in any file, and Alt+Shift+- forward.
- Right-clicking the text opens a menu, with a CSV section for tables. "CSV: Find Errors" underlines and lists every bad line.
- Clicking the syntax in the status bar changes it.
- The Preferences and Help menus are gone; the gear button has what they had.
- Zoom In is Ctrl++, also on keyboards where + takes Shift. Ctrl+= still works.
- Fixed: notes shown at the start, such as how many unsaved files were recovered, were replaced at once when a file was opening.
- Fixed: completion opened after a number with a decimal point.

## 0.7.1-alpha · 22 December 2026

- Tables: CSV, TSV and other delimited files show each column in its own colour and name the field at the caret and under the pointer. Commands line the columns up, check the rows, choose the separator and run SQL queries.
- `settings.ini` shows everything that is in force. Every key that a command has by default is a line under `[keys]`, F5 for running a Python file included, and a commented-out line leaves its command without keys. Files from earlier versions get the settings and keys they lack at the first start.
- "New Python File" and its Ctrl+Shift+Y are gone.
- Fixed: the text jumped up and down when the minimap was dragged to the end of a file.
- Fixed: typing did nothing, and STC could crash, in a file that had become shorter since the last session.

## 0.7.0-alpha · 22 December 2026

- Brackets and quotes close as they are typed (`auto_match_enabled`), and the pair around the caret is underlined (`match_brackets`).
- Files that are not UTF-8 open and are saved in the encoding they came in: UTF-16, Windows-1252 or the `fallback_encoding`. "Save with Encoding" converts them.
- Files up to 2 GiB open; the limit was 128 MiB. Finding text in files over 4 MiB is many times faster.
- Fixed: a crash when problems were updated while the card with a name's definition was open.
- Fixed: a light line beside the minimap, and a light scrollbar, after switching from a Markdown file.

## 0.6.9 · 22 December 2026

- Saving a Python file also sorts its imports (`sort_imports_on_save`).
- Formatting on save, F4 for a Python prompt, F6 to step through results and Ctrl+Shift+Y for a new Python file are defaults. The "Apply Personal Preset" command is gone.
- Find in Files has Find, Where and Replace rows, and its results have a minimap.
- The side bar follows the file being edited (`follow_file`) and has its own `font_size`.
- Markdown is highlighted, on a light page.
- Moving through the list of problems moves the text to each one.
- Fixed: blurred text in the find fields under some desktop themes, a current match too pale to read, and a missing icon in About.

## 0.6.8 · 22 December 2026

- Several folders in one project.
- Marks beside lines that differ from git.
- File icons, and the computer's processor and memory use, in the side bar.
- A save that could not format says why, and STC can install ty and Ruff.

## 0.6.7 · 22 December 2026

- Files dropped from a file manager open in the pane under the pointer.
- The other occurrences of a double-clicked word are marked.
- The horizontal scrollbar ends at the widest line.
- Hidden files can be left out of the side bar.

## 0.6.6 · 21 December 2026

- The Mariana colours.
- Settings and keys in one file, `settings.ini`.
- A card with the definition and documentation of the name under the pointer.
- Find in Files searches folders outside the project and shows lines of context.

## 0.6.5 · 21 December 2026

- Python runs and prompts open in editor tabs instead of a terminal panel.
- `python_venv_path`, and a search for the nearest `.venv` above the file.

## 0.6.4 · 21 December 2026

- Tabs can be dragged within and between panes, and unsaved ones are underlined.
- Fixed: a crash on clicking after quick pane changes with the ibus input method.

## 0.6.3 · 21 December 2026

- Panes as in the Origami package, a side bar that browses the disk and has a right-click menu, and an About dialog.

## 0.6.2 · 21 December 2026

- The minimap marks the selection, search matches and problems.

## 0.6.1 · 21 December 2026

- A menu bar, a gear button, a minimap, and JetBrains Mono as the editor font.

## 0.6 · 21 December 2026

- An installer with rollback, restart into a new build without losing unsaved text, crash reports, and documented configuration.

## 0.5 · 21 December 2026

- LaTeX: main document detection, latexmk builds, SyncTeX, completion, snippets and spellchecking.

## 0.4 · 20 December 2026

- Python: ty, Pyright and Ruff, interpreter selection, and runs with clickable tracebacks.

## Before 0.4 · 20 December 2026

- The engine, everyday editing, safe saves, crash recovery, sessions, project navigation and Find in Files.
