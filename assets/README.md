# 构建期素材

## `wqy-bitmap-song-monospaced-16px-square.ttf`

- 字体元数据中的名称与许可声明：
  > WenQuanYi Bitmap Song — GNU General Public License v2, with a document-embedding clause (WenQuanYi Project, Qianqian Fang)
- 用途：只作为构建期素材，由 `tools/gen_ui_assets.py` 提取本次配置与 UI 实际用到的 16px 字形，转换成 17×16 的 1bpp 表写入构建目录，不复制进源码树。字体文件本身不会被复制到固件里。
- 许可证文本：同目录 `WQY-LICENSE.txt`（GNU GPL v2 正文加文档嵌入例外），并随字体文件一起分发。
- 字体路径可以在品牌配置的 `font` 字段中替换成其他有相应授权的中文字体。

## `font-extra.txt`

可选的额外字符表，默认被品牌配置的 `extra_glyphs_file` 引用。也可以直接在配置的 `extra_glyphs` 字符串里写字符。

## 标识图片

仓库不附带机构标识。构建时在品牌配置的 `emblem` 字段指向自备图片；省略或 `null` 时生成器绘制一枚中性的盾形占位图标。单色标识按 1 位掩码处理并用 `colors.accent` 着色；多色标识保留原色，以调色板加 4 位 alpha 生成四种尺寸。图片处理规则见 `config/README.md`。
