# Code blocks across a page break

In print, a block cut by a page break closes at the foot of the page and opens the next one with its border and padding; a short block moves to the next page whole. See the [validation notes](../code-block-page-close-validation.md).

Paragraph 1: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 2: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 3: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 4: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 5: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 6: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 7: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 8: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 9: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 10: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 11: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 12: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 13: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 14: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 15: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 16: filler text that takes a full line or two so the next block lands near the foot of the page.

A regression summary, wider than a narrow page and longer than the space left:

```text
                            OLS Regression Results                            
==============================================================================
Dep. Variable:            Consumption   R-squared:                       0.813
Model:                            OLS   Adj. R-squared:                  0.792
Method:                 Least Squares   F-statistic:                     38.04
Date:                Sun, 13 Dec 2026   Prob (F-statistic):           2.76e-12
Time:                        06:22:04   Log-Likelihood:                -114.39
No. Observations:                  40   AIC:                             238.8
Df Residuals:                      35   BIC:                             247.2
Df Model:                           4                                         
Covariance Type:            nonrobust                                         
===============================================================================
                  coef    std err          t      P>|t|      [0.025      0.975]
-------------------------------------------------------------------------------
Intercept      61.4282     31.378      1.958      0.058      -2.272     125.128
Price          -2.5655      1.013     -2.533      0.016      -4.622      -0.509
leave_time     -0.0299      0.070     -0.426      0.673      -0.173       0.113
Income          3.4845      1.795      1.941      0.060      -0.160       7.129
Temperature     0.4193      0.051      8.264      0.000       0.316       0.522
==============================================================================
Omnibus:                        2.523   Durbin-Watson:                   0.895
Prob(Omnibus):                  0.283   Jarque-Bera (JB):                2.076
Skew:                          -0.555   Prob(JB):                        0.354
Kurtosis:                       2.891   Cond. No.                     6.21e+03
==============================================================================

Notes:
[1] Standard Errors assume that the covariance matrix of the errors is correctly specified.
[2] The condition number is large, 6.21e+03. This might indicate that there are
strong multicollinearity or other numerical problems.
```

Paragraph 1: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 2: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 3: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 4: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 5: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 6: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 7: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 8: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 9: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 10: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 11: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 12: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 13: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 14: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 15: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 16: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 17: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 18: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 19: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 20: filler text that takes a full line or two so the next block lands near the foot of the page.

A short block of five rows near the foot of a page:

```python
import pandas as pd
df = pd.read_csv('data.csv')
print(df.head())
print(df.describe())
print(df.corr())
```

Paragraph 1: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 2: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 3: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 4: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 5: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 6: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 7: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 8: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 9: filler text that takes a full line or two so the next block lands near the foot of the page.

Paragraph 10: filler text that takes a full line or two so the next block lands near the foot of the page.

A block of 70 rows:

```text
row 1
row 2
row 3
row 4
row 5
row 6
row 7
row 8
row 9
row 10
row 11
row 12
row 13
row 14
row 15
row 16
row 17
row 18
row 19
row 20
row 21
row 22
row 23
row 24
row 25
row 26
row 27
row 28
row 29
row 30
row 31
row 32
row 33
row 34
row 35
row 36
row 37
row 38
row 39
row 40
row 41
row 42
row 43
row 44
row 45
row 46
row 47
row 48
row 49
row 50
row 51
row 52
row 53
row 54
row 55
row 56
row 57
row 58
row 59
row 60
row 61
row 62
row 63
row 64
row 65
row 66
row 67
row 68
row 69
row 70
```

The end.
