b.
a(a).

a :- a(X).
c(a) :- a.
a(b) :- c(*), b.
x :- a(b).
%% { "options": ["0"]
%% , "solutions": [["a", "b", "x", "a(a)", "a(b)", "c(a)"]] }
