# CherryTree XML

`read_node` with `format: "xml"` returns a rich_text node's content as CherryTree XML, and `set_node_content` with `format: "xml"` replaces it. Use this when Markdown and `format_text` are not enough, for example many colors, fonts and justification across a page. For ordinary edits prefer Markdown and `format_text`.

## The format

The content is a sequence of elements, without a root element:

```xml
<rich_text scale="h1">Title
</rich_text><rich_text>Plain text, </rich_text><rich_text weight="heavy" foreground="#c00000">bold red</rich_text><rich_text>.
</rich_text><codebox char_offset="32" frame_width="500" frame_height="100" width_in_pixels="1" syntax_highlighting="sh" highlight_brackets="1" show_line_numbers="0" auto_resize_h="1">ls -l</codebox>
```

`rich_text` attributes: `weight="heavy"`, `style="italic"`, `underline="single"`, `strikethrough="true"`, `family="monospace"` (or a font family), `scale` (`h1`…`h6`, `small`, `sup`, `sub`), `foreground` / `background` (`#rrggbb`), `justification` (`center`, `right`, `fill`), `indent` (a number), `link` (`webs <url>`, `node <id> [anchor]`).

Text is XML-escaped (`&amp;`, `&lt;`), and newlines are part of the text.

Objects are `codebox`, `table` (with `row` / `cell` children, header row **last**) and `encoded_png` (images, anchors, LaTeX, files). Their `char_offset` is recomputed, so it need not be exact.

## Images and attached files

Their data is left out of the XML: such an element has no content and an attribute `keep="<object index>"`. Leave `keep` as it is, and the write puts the data back. You may move these elements in the page or change their other attributes. Images and files in the cells of a table come with their data, and `keep` does not work there. An element dropped from the new XML is a deleted object, which the user must confirm.

## Errors

The XML is checked before anything is changed. It is refused, with an error that names what is wrong, when:

- it is not well formed;
- an element or an attribute is not known (`<p>`, `<b>`, `bold="true"`), or is at a place where it cannot be;
- there is text outside of `rich_text`; only line breaks between elements are allowed;
- a value is wrong, such as `col_max="auto"` or a color without `#`;
- a table has no rows, a row has no cells, or a table with elements in its cells has no `is_rich="1"`;
- an `encoded_png` has neither data nor `keep`, or `keep` does not name an image or file of the node.

What `read_node` gave for the page is always accepted.
