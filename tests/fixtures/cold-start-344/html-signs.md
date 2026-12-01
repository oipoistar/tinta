# Signs that only appear once the text is read

Some passes over a document run only when the sign they look for is in the
file. A sign can also be written so that it is not there as a character
until the text is read: as a numbered character reference inside an HTML
block, or behind a backslash. Each block below must read the same whether
or not the sign occurs anywhere else in the document.

<div>&#58;rocket&#58; an emoji written with two numbered colons</div>

<p>H&#126;2&#126;O, a subscript written with numbered tildes</p>

<p>&#91;&#91;Wiki page]] a wiki link written with numbered brackets</p>

<p>notes&#46;md, a file reference written with a numbered full stop</p>

A wiki link whose second bracket is escaped: [\[Escaped page]]

<p><blockquote><p>[!NOTE]</p><p>A callout nested in a paragraph of an HTML block.</p></blockquote></p>

The last paragraph has no sign of its own
