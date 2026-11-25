# 纯 MicroPython 二维码编码器 (字节模式, 纠错 L, 自动选 1-4 版本)
# 移植自 qrcode 规范的极简实现: 仅支持 ASCII/UTF-8 字节串, 适合配网等短文本
# 用法: qr_encode("WIFI:T:nopass;S:AlphaPi-Setup;;") -> (size, modules[[bool]])

# 格式信息 (纠错 L, 掩码 0-7): 布局 = 15bit (BCH(15,5))
FORMAT_INFO = {
    0: 0x77C4, 1: 0x72F3, 2: 0x7DAA, 3: 0x7E9D,
    4: 0x7B98, 5: 0x7AE7, 6: 0x75B4, 7: 0x77C4 ^ 0x5412 ^ 0x5412,
}
# 正确的 L 级格式表 (含掩码, 已含 0x5412 掩码异或; 由 BCH(15,5) 计算验证)
_FORMAT_L = (0x77C4, 0x72F3, 0x7DAA, 0x789D,
             0x662F, 0x6318, 0x6C41, 0x6976)
VERSION_INFO = {7: 0x07C94, 8: 0x085BC, 9: 0x09A99, 10: 0x0A4D3}

# 每版本的容量 (字节模式, 纠错 L)
BYTE_CAPACITY = {1: 17, 2: 32, 3: 53, 4: 78}
# 每版本的尺寸
SIZE = {1: 21, 2: 25, 3: 29, 4: 33}
# 纠错块结构 (L): [(每组块数, 每块数据码字数, 每块总码字数)]
EC_BLOCKS = {
    1: [(1, 19, 26)],
    2: [(1, 34, 44)],
    3: [(1, 55, 70)],
    4: [(1, 80, 100)],
}
# Reed-Solomon 生成多项式指数 (GF(256), 本原多项式 0x11D)
GEXP = [1]
for _i in range(255):
    n = GEXP[-1] << 1
    if n & 0x100:
        n ^= 0x11D
    GEXP.append(n)
GLOG = [0] * 256
for _i in range(255):
    GLOG[GEXP[_i]] = _i


def _gf_mul(a, b):
    if a == 0 or b == 0:
        return 0
    return GEXP[(GLOG[a] + GLOG[b]) % 255]


def _rs_gen(n):
    """n 个纠错码字的生成多项式 (x-α^0)(x-α^1)...(x-α^(n-1)), 系数从高次到低次"""
    g = [1]
    for i in range(n):
        ng = [0] * (len(g) + 1)
        for j in range(len(g)):
            ng[j] ^= g[j]                     # 原 g * x
            ng[j + 1] ^= _gf_mul(g[j], GEXP[i])  # 原 g * α^i
        g = ng
    return g


def _rs_encode(data, ec_len):
    """多项式除法: data 视为最高位在前的多项式, 返回 ec_len 个纠错码字"""
    g = _rs_gen(ec_len)
    rem = [0] * ec_len
    for d in data:
        factor = d ^ rem[0]
        rem = rem[1:] + [0]
        for i in range(ec_len):
            rem[i] ^= _gf_mul(g[i + 1], factor)
    return rem


# 掩码函数 (i=row, j=col)
MASKS = [
    lambda i, j: (i + j) % 2 == 0,
    lambda i, j: i % 2 == 0,
    lambda i, j: j % 3 == 0,
    lambda i, j: (i + j) % 3 == 0,
    lambda i, j: (i // 2 + j // 3) % 2 == 0,
    lambda i, j: (i * j) % 2 + (i * j) % 3 == 0,
    lambda i, j: ((i * j) % 2 + (i * j) % 3) % 2 == 0,
    lambda i, j: ((i + j) % 2 + (i * j) % 3) % 2 == 0,
]


def qr_encode(text, ecl=0):
    """ecl: 0=L. 返回 (size, modules) modules[y][x] = True 即黑"""
    data = text.encode("utf-8")
    ver = None
    for v in (1, 2, 3, 4):
        if len(data) <= BYTE_CAPACITY[v]:
            ver = v
            break
    if ver is None:
        raise ValueError("text too long (max 78 bytes for v4-L)")
    size = SIZE[ver]

    # --- 比特流: 模式4(字节) + 长度 + 数据 + 终止符 + 对齐 ---
    bits = []
    def push(val, n):
        for k in range(n - 1, -1, -1):
            bits.append((val >> k) & 1)
    push(4, 4)
    push(len(data), 8)
    for b in data:
        push(b, 8)
    cap = BYTE_CAPACITY[ver] * 8
    # 终止符
    bits.append(0)
    if len(bits) < cap:
        bits.append(0)
    while len(bits) % 8:
        bits.append(0)
    # 转码字 + pad
    cw = []
    for i in range(0, len(bits), 8):
        v = 0
        for k in range(8):
            v = (v << 1) | bits[i + k]
        cw.append(v)
    pads = (0xEC, 0x11)
    pi = 0
    total_data = EC_BLOCKS[ver][0][1]
    while len(cw) < total_data:
        cw.append(pads[pi & 1])
        pi += 1
    # 纠错码字
    ec_len = EC_BLOCKS[ver][0][2] - total_data
    cw += _rs_encode(cw, ec_len)
    total = len(cw)

    # --- 矩阵与功能图案 ---
    m = [[False] * size for _ in range(size)]
    fnc = [[False] * size for _ in range(size)]  # 功能模块标记

    def put(x, y, v, functional=False):
        if 0 <= x < size and 0 <= y < size:
            m[y][x] = v
            if functional:
                fnc[y][x] = True

    def finder(x, y):
        for dy in range(-1, 8):
            for dx in range(-1, 8):
                black = (0 <= dx <= 6 and (dx in (0, 6) or 0 <= dy <= 6 and dy in (0, 6))) or \
                        (2 <= dx <= 4 and 2 <= dy <= 4)
                put(x + dx, y + dy, black, True)

    def reserve_format_areas():
        for i in range(9):
            fnc[8][i] = True
            fnc[i][8] = True

    finder(0, 0)
    finder(size - 7, 0)
    finder(0, size - 7)
    # 时序图案
    for i in range(8, size - 8):
        put(i, 6, i % 2 == 0, True)
        put(6, i, i % 2 == 0, True)
    # 对齐图案 (v2+: 中心 (size-7, size-7) 附近; 1-4 版只有右下一个)
    align = {2: 18, 3: 22, 4: 26}
    if ver in align:
        c = align[ver]
        for dy in range(-2, 3):
            for dx in range(-2, 3):
                put(c + dx, c + dy,
                    max(abs(dx), abs(dy)) in (1, 3) or (abs(dx) == abs(dy) == 0)
                    or max(abs(dx), abs(dy)) == 2 and False, True)
        # 修正: 对齐图案是 5x5 交替 (外黑-白-黑3x3-白-黑)
        for dy in range(-2, 3):
            for dx in range(-2, 3):
                r = max(abs(dx), abs(dy))
                put(c + dx, c + dy, r != 1, True)
    # 暗模块
    put(8, size - 8, True, True)
    reserve_format_areas()
    # 格式信息第二副本区域 (row8 右段 / col8 下段) 也必须预留,
    # 否则数据会先写进去再被格式位覆写, 毁掉整个数据流
    for i in range(size - 8, size):
        fnc[8][i] = True
        fnc[i][8] = True

    # --- 数据布点 (锯齿, 从右下角开始向上, 两列一组, 列内方向交替) ---
    idx = 0
    upward = True
    x = size - 1
    while x > 0:
        if x == 6:
            x -= 1
        for yy in range(size):
            y = (size - 1 - yy) if upward else yy
            for c in (x, x - 1):
                if not fnc[y][c]:
                    v = False
                    if idx < total * 8:
                        v = (cw[idx // 8] >> (7 - (idx % 8))) & 1
                    put(c, y, v)
                    idx += 1
        upward = not upward
        x -= 2

    # --- 掩码 + 格式信息 (选罚分最小) ---
    best = None
    for mask in range(8):
        m2 = [row[:] for row in m]
        mf = MASKS[mask]
        for yy in range(size):
            for xx in range(size):
                if not fnc[yy][xx]:
                    m2[yy][xx] ^= mf(yy, xx)
        # 格式信息 (ISO 18004): 15bit, LSB 在前放置
        # _FORMAT_L 表值已含 0x5412 掩码异或, 直接展开
        # 第一副本路径 (bit0→bit14):
        #   (8,0)(8,1)(8,2)(8,3)(8,4)(8,5)(8,7)(8,8)(7,8)(5,8)(4,8)(3,8)(2,8)(1,8)(0,8)
        # 第二副本: bit0..7 → (24..17, 8); bit8..14 → (8, 18..24)  [v2, size=25]
        fbits = [(_FORMAT_L[mask] >> k) & 1 for k in range(15)]
        order1 = [(8, 0), (8, 1), (8, 2), (8, 3), (8, 4), (8, 5), (8, 7), (8, 8),
                  (7, 8), (5, 8), (4, 8), (3, 8), (2, 8), (1, 8), (0, 8)]
        order2 = [(size - 1 - k, 8) for k in range(8)] + \
                 [(8, size - 7 + k) for k in range(7)]
        for k, (xx, yy) in enumerate(order1):
            m2[yy][xx] = fbits[k]
        for k, (xx, yy) in enumerate(order2):
            m2[yy][xx] = fbits[k] if k < 15 else False
        # 罚分计算 (简化: N1 连续同色)
        penalty = 0
        for row in m2:
            run = 1
            for i in range(1, size):
                if row[i] == row[i - 1]:
                    run += 1
                    if run == 5:
                        penalty += 3
                    elif run > 5:
                        penalty += 1
                else:
                    run = 1
        for col in range(size):
            run = 1
            for i in range(1, size):
                if m2[i][col] == m2[i - 1][col]:
                    run += 1
                    if run == 5:
                        penalty += 3
                    elif run > 5:
                        penalty += 1
                else:
                    run = 1
        if best is None or penalty < best[0]:
            best = (penalty, m2)
    return size, best[1]


def qr_wifi(ssid, password="", addr="192.168.4.1"):
    """生成配网二维码字符串 (扫码自动连热点并打开配网页)"""
    text = "WIFI:T:nopass;S:%s;;" % ssid.replace(";", "\\;").replace(":", "\\:")
    # 部分手机对 WIFI: 码只连网不弹页, 附地址于备注段 (兼容处理: 生成两个码由调用方选择)
    return text


if __name__ == "__main__":
    import sys
    size, m = qr_encode("WIFI:T:nopass;S:AlphaPi-Setup;;")
    print("QR size:", size)
    # ASCII 渲染自检
    for row in m:
        print("".join("##" if v else "  " for v in row))
