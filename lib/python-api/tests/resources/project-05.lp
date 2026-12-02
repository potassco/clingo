% projection of classically negated atoms
-p(1,2).
{ q(1..3) }.
a(X) :- q(X), -p(X,Y).
b(X) :- q(X), not -p(X,_).

#show a/1.
#show b/1.
#show q/1.

%% { "options": ["0", "--project-anonymous"]
%% , "solutions": [[], ["a(1)", "b(2)", "b(3)", "q(1)", "q(2)", "q(3)"], ["a(1)", "b(2)", "q(1)", "q(2)"], ["a(1)", "b(3)", "q(1)", "q(3)"], ["a(1)", "q(1)"], ["b(2)", "b(3)", "q(2)", "q(3)"], ["b(2)", "q(2)"], ["b(3)", "q(3)"]] }
