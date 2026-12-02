% conditions of head aggregate elements can depend on earlier heads
d(1..3).
3 { p(X) : d(X), q(X) } :- d(1).
q(1).
q(X+1) :- p(X).
#show p/1.

%% { "options": ["0"]
%% , "solutions": [["p(1)", "p(2)", "p(3)"]] }
