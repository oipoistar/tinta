# Numbers on inline equations

An equation written inside a line can carry a number and a name, as one on
its own line can: $E = mc^2 \tag{3} \label{eq:e}$. This document has no
`$$` equation and no HTML block, which is the case that went wrong: the
numbers were only collected when one of those was there.

Its number can be asked for from anywhere: see $\eqref{eq:e}$, and in words
see @eq:e.

- In a list item as well: $a^2 + b^2 = c^2 \tag{4} \label{eq:pythagoras}$
- and referred to from another: $\eqref{eq:pythagoras}$

> A quote that refers to both: $\eqref{eq:e}$ and $\eqref{eq:pythagoras}$.

| Equation | Reference |
|---|---|
| $E = mc^2$ | $\eqref{eq:e}$ |
| Pythagoras | @eq:pythagoras |

A reference to a name that does not exist stays marked: $\eqref{eq:none}$.
