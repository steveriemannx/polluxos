# PolluxOS: zsh prompt configuration. Only the pieces needed for a macOS-style
# prompt live here; everything else keeps the zsh defaults, and users can add
# their own settings in ~/.zshrc.local or similar.
#
# Prompt: user@host directory %
#   %n  user name
#   %m  short host name
#   %1~ current directory (~ for home, last component for deeper paths;
#       replace with %~ for the full path)
#   %#  % for normal users, # for root
# config/rc.conf sets hostname="polluxos"; keep a fallback so an empty
# hostname does not render as "user@ ~ %".
[[ -n $HOST ]] || HOST=polluxos
export PS1='%n@%m %1~ %# '
