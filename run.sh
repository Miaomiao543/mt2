#!/bin/sh
# 用法: sh run.sh
# 1) 在 tmp 目录生成 a.sh / b.sh
# 2) 分别执行 a.sh、b.sh 并一直等待
# 3) 输入 ex 后按 PID 结束 a，最后 exit 0

TMP_DIR="${TMP_DIR:-/data/local/tmp}"
A="$TMP_DIR/a.sh"
B="$TMP_DIR/b.sh"

mkdir -p "$TMP_DIR" || exit 1

# a.sh：第一行内容
cat >"$A" <<'EOF'
sh /data/local/Temporary-Procedure/ai02
EOF

# b.sh：第二行内容
cat >"$B" <<'EOF'
am start -n com.android.fxs467123.aiclient/.MainActivity
EOF

chmod 755 "$A" "$B"

# 后台执行，保证前台还能读取输入
sh "$A" &
A_PID=$!

sh "$B" &

echo "a.sh 进程 PID: $A_PID"
echo "输入 ex 结束 a 并退出"

# 一直等待，直到输入 ex
while :; do
    printf '> '
    read -r cmd || break
    [ "$cmd" = "ex" ] && break
done

# 按 PID 结束 a
kill "$A_PID" 2>/dev/null
wait "$A_PID" 2>/dev/null

exit 0
