# PolluxOS: zsh 配置 —— 只放「开箱就是 macOS 那种提示符」需要的东西，
# 其余保持 zsh 默认值，用户自己的 ~/.zshrc 想加什么再加。
#
# macOS 风格提示符: 用户名@主机名 当前目录 %   例如  shxu@polluxos ~ %
#   %n  用户名
#   %m  主机名(短)
#   %1~ 当前目录: home 显示 ~, 深层目录只显示最后一级 (和 macOS 一样;
#       要看完整路径就把 %1~ 换成 %~)
#   %#  普通用户显示 %, root 显示 #
# 镜像的 config/rc.conf 里已经 hostname="polluxos"，这里再兜一层底：万一
# hostname 为空，%m 什么都不显示，提示符会变成 "shxu@ ~ %"。
[[ -n $HOST ]] || HOST=polluxos
export PS1='%n@%m %1~ %# '
