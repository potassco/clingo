% conditions shared with aggregate elements of an earlier component are
% recognized as recursive in conditional literals
d(1..2).
#count { Y,Y : p(Y) : d(Y), not q(Y) } = 0 :- d(X), not p(X).
p(X) :- d(X), p(Y) : p(Y), not q(Y).
{ q(2) }.
#show p/1. #show q/1.

%% { "options": ["0"]
%% , "solutions": [["p(1)", "p(2)"], ["p(1)", "p(2)", "q(2)"]] }
