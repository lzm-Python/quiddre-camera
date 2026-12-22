#!/bin/sh
# Quiddre Camera OS - A/B 槽升级工具
# 用法：qcam-update status | apply <镜像> [sha256] | boot-check | confirm | rollback
#
# 依赖：/boot/firmware 下两个文件
#   cmdline.txt          内核命令行，root=PARTUUID= 决定从哪个槽启动
#   qcam-slots.conf      本工具维护的槽状态
set -eu

SLOTS=${QCAM_SLOTS:-/boot/firmware/qcam-slots.conf}
CMDLINE=${QCAM_CMDLINE:-/boot/firmware/cmdline.txt}

log() { printf '[qcam-update] %s\n' "$*" >&2; }
die() { log "错误：$*"; exit 1; }

get_var() {
    [ -f "$SLOTS" ] || return 0
    sed -n "s/^$1=//p" "$SLOTS" | head -n 1
}

set_var() {
    key=$1
    val=$2
    [ -f "$SLOTS" ] || : > "$SLOTS"
    tmp="$SLOTS.tmp"
    awk -v k="$key" -v v="$val" '
        BEGIN { done = 0 }
        $0 ~ "^" k "=" { print k "=" v; done = 1; next }
        { print }
        END { if (!done) print k "=" v }
    ' "$SLOTS" > "$tmp"
    mv "$tmp" "$SLOTS"
}

need_root() {
    [ "$(id -u)" -eq 0 ] || die "需要 root"
}

slot_dev() {
    case $1 in
        a) get_var part_a ;;
        b) get_var part_b ;;
        *) die "槽名只能是 a 或 b" ;;
    esac
}

slot_uuid() {
    case $1 in
        a) get_var uuid_a ;;
        b) get_var uuid_b ;;
        *) die "槽名只能是 a 或 b" ;;
    esac
}

point_cmdline_to() {
    slot=$1
    uuid=$(slot_uuid "$slot")
    [ -n "$uuid" ] || die "槽 $slot 没配 PARTUUID"
    [ -f "$CMDLINE" ] || die "找不到 $CMDLINE"
    grep -q 'root=PARTUUID=' "$CMDLINE" || die "cmdline.txt 里没有 root=PARTUUID="
    cp "$CMDLINE" "$CMDLINE.bak"
    sed -i "s|root=PARTUUID=[^ ]*|root=PARTUUID=$uuid|" "$CMDLINE"
    log "下次将从槽 $slot 启动（PARTUUID=$uuid）"
}

cmd_status() {
    printf '活动槽：%s\n' "$(get_var active)"
    printf '待确认槽：%s\n' "$(get_var pending)"
    printf '本次已连续启动失败次数：%s / 上限 %s\n' "$(get_var boot_count)" "$(get_var max_boot)"
    printf 'A：%s  PARTUUID=%s\n' "$(get_var part_a)" "$(get_var uuid_a)"
    printf 'B：%s  PARTUUID=%s\n' "$(get_var part_b)" "$(get_var uuid_b)"
}

cmd_apply() {
    img=${1:-}
    sha=${2:-}
    [ -n "$img" ] || die "用法：qcam-update apply <镜像> [sha256]"
    [ -f "$img" ] || die "镜像不存在：$img"

    if [ -n "$sha" ]; then
        log "校验 sha256…"
        actual=$(sha256sum "$img" | awk '{print $1}')
        [ "$actual" = "$sha" ] || die "校验失败：期望 $sha，实际 $actual"
    else
        log "没给 sha256，跳过校验（不推荐）"
    fi

    active=$(get_var active)
    case "$active" in
        a) target=b ;;
        b) target=a ;;
        *) die "slots.conf 里 active 不是 a/b，先初始化" ;;
    esac
    dev=$(slot_dev "$target")
    [ -b "$dev" ] || die "$dev 不是块设备"

    log "写入槽 $target（$dev）…"
    umount "$dev" 2>/dev/null || true
    dd if="$img" of="$dev" bs=4M conv=fsync status=progress || die "写镜像失败"
    sync

    point_cmdline_to "$target"
    set_var pending "$target"
    set_var boot_count 0
    set_var last_apply "$(date -Iseconds 2>/dev/null || date)"
    log "写完了。重启后如果连续 $(get_var max_boot) 次起不来会自动回滚到槽 $active"
}

cmd_boot_check() {
    pending=$(get_var pending)
    [ -n "$pending" ] || exit 0
    cnt=$(get_var boot_count)
    cnt=${cnt:-0}
    cnt=$((cnt + 1))
    set_var boot_count "$cnt"
    max=$(get_var max_boot)
    max=${max:-3}
    log "新槽 $pending 第 $cnt 次尝试启动（上限 $max）"
    if [ "$cnt" -gt "$max" ]; then
        active=$(get_var active)
        log "连续失败超限，回滚到槽 $active"
        point_cmdline_to "$active"
        set_var pending ""
        set_var boot_count 0
        rb=$(get_var rollbacks)
        rb=${rb:-0}
        set_var rollbacks "$((rb + 1))"
    fi
}

cmd_confirm() {
    pending=$(get_var pending)
    [ -n "$pending" ] || exit 0
    set_var active "$pending"
    set_var pending ""
    set_var boot_count 0
    log "槽 $pending 确认健康，已成为活动槽"
}

cmd_rollback() {
    active=$(get_var active)
    [ -n "$active" ] || die "不知道活动槽是哪个"
    point_cmdline_to "$active"
    set_var pending ""
    set_var boot_count 0
    log "已手工回滚，重启后进槽 $active"
}

case ${1:-} in
    status)     cmd_status ;;
    apply)      shift; cmd_apply "$@" ;;
    boot-check) cmd_boot_check ;;
    confirm)    cmd_confirm ;;
    rollback)   cmd_rollback ;;
    *)
        printf '用法：%s status | apply <镜像> [sha256] | boot-check | confirm | rollback\n' "$0" >&2
        exit 1
        ;;
esac
