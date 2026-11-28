# Lumen UI 框架（core + widget + fonts + 精简 u8g2）
# 源码来自 https://github.com/Xulijun180/LUMEN，仅做 ESP-IDF 组件化封装
file(GLOB LUMEN_U8G2_SRC "${CMAKE_CURRENT_LIST_DIR}/u8g2/csrc/*.c")

idf_component_register(
    SRCS
        "core/lm_anim.c"
        "core/lm_math.c"
        "core/lm_gfx.c"
        "core/lm_cjk.c"
        "core/lm_input.c"
        "core/lm_settings.c"
        "core/lm_ui.c"
        "core/lm_overlay.c"
        "widget/lm_widgets.c"
        "widget/lm_menu.c"
        "widget/lm_icons.c"
        "fonts/u8g2_fonts_subset.c"
        ${LUMEN_U8G2_SRC}
    INCLUDE_DIRS
        "core"
        "widget"
        "fonts"
        "u8g2/csrc"
    # GB2312 点阵字库（tools/gen_cjk_font.py 生成），直接链进固件 rodata
    # cjk16 = HZK16 16x16（默认），cjk12 = HZK12 12x12（紧凑模式）
    EMBED_FILES
        "fonts/cjk16.bin"
        "fonts/cjk12.bin"
)

# u8g2 是第三方代码，关掉告警
set_source_files_properties(${LUMEN_U8G2_SRC} PROPERTIES COMPILE_OPTIONS "-w")

target_compile_options(${COMPONENT_LIB} PRIVATE
    -Wno-unused-parameter
    -Wno-missing-field-initializers
    -fsingle-precision-constant
)

# 依赖 libm（弹簧/贝塞尔用到 sinf/cosf/sqrtf）
target_link_libraries(${COMPONENT_LIB} INTERFACE m)
