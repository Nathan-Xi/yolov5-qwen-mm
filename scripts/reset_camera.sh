#!/usr/bin/env bash
# ──────────────────────────────────────────────────────────────────────────────
# 不重启彻底清掉 /dev/video11（rkisp）的占用/卡死状态。
# 顺序：杀进程 → 验证 → STREAMOFF → media 拓扑重置 → 驱动 unbind/rebind。
# 用法： ./scripts/reset_camera.sh [video节点]   默认 /dev/video11
# ──────────────────────────────────────────────────────────────────────────────
set -u

DEV="${1:-/dev/video11}"

# /dev/video11 → 形如 video11
VNAME="$(basename "$DEV")"

echo "================ reset_camera: $DEV ================"

# ── 1) 杀掉占用进程 ──────────────────────────────────────────────────────────
echo "[1/5] killing leftover processes..."
sudo pkill -9 -f yolov5-ds-mm 2>/dev/null && echo "   killed yolov5-ds-mm" || true
sudo pkill -9 -f "v4l2src.*${VNAME}" 2>/dev/null || true
sudo fuser -k "$DEV" 2>/dev/null && echo "   fuser -k hit" || true
sleep 1

# ── 2) 验证是否还有进程占着 ─────────────────────────────────────────────────
echo "[2/5] checking holders..."
HOLDERS="$(sudo fuser "$DEV" 2>/dev/null)"
if [ -n "$HOLDERS" ]; then
    echo "   ⚠ 仍被进程占用: $HOLDERS"
    sudo lsof "$DEV" 2>/dev/null || true
    echo "   请手动 sudo kill -9 $HOLDERS 后重跑本脚本。"
else
    echo "   无进程占用。"
fi

# ── 3) STREAMOFF 所有 ISP 相关节点 ───────────────────────────────────────────
echo "[3/5] STREAMOFF on ${DEV} and siblings..."
sudo v4l2-ctl --device="$DEV" --streamoff 2>/dev/null && echo "   streamoff $DEV ok" || true
for v in /dev/video1[0-9]; do
    [ -e "$v" ] || continue
    sudo v4l2-ctl --device="$v" --streamoff 2>/dev/null || true
done

# ── 4) 重置 rkisp 所在的 media 拓扑 ─────────────────────────────────────────
echo "[4/5] media-ctl reset (rkisp)..."
for m in /dev/media*; do
    [ -e "$m" ] || continue
    if media-ctl -d "$m" -p 2>/dev/null | grep -qi rkisp; then
        sudo media-ctl -d "$m" --reset 2>/dev/null && echo "   reset $m ok" || true
        break
    fi
done

# ── 5) 仍 busy → 驱动级 unbind/rebind（最强一招）─────────────────────────────
echo "[5/5] driver unbind/rebind if still busy..."
if sudo fuser "$DEV" 2>/dev/null | grep -q .; then
    echo "   仍被占用，跳过 unbind（请先杀进程）。"
else
    # /sys/class/video4linux/video11/device → platform 设备
    PLAT="$(readlink -f /sys/class/video4linux/${VNAME}/device 2>/dev/null)"
    if [ -n "$PLAT" ] && [ -L "$PLAT/driver" ]; then
        DRV="$(basename "$(readlink -f "$PLAT/driver")")"
        DEVID="$(basename "$PLAT")"
        echo "   unbind $DEVID from $DRV..."
        echo "$DEVID" | sudo tee "/sys/bus/platform/drivers/${DRV}/unbind" 2>/dev/null || true
        sleep 1
        echo "$DEVID" | sudo tee "/sys/bus/platform/drivers/${DRV}/bind" 2>/dev/null || true
        sleep 1
        echo "   rebind done."
    else
        echo "   找不到 ${VNAME} 的 platform 驱动 sysfs 路径，跳过 unbind/rebind。"
        echo "   手动: ls /sys/bus/platform/drivers/ | grep -i isp  再 unbind/rebind。"
    fi
fi

# ── 最终确认 ─────────────────────────────────────────────────────────────────
echo "---------------- result ----------------"
if sudo fuser "$DEV" 2>/dev/null | grep -q .; then
    echo "❌ $DEV 仍被占用: $(sudo fuser "$DEV" 2>/dev/null) — 可能需 reboot。"
else
    echo "✅ $DEV 已空闲，可以跑新二进制了。"
fi
