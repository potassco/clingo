% tautological conditional literals in the body hold
d(1..2).
q(Y) : d(Y) :- q(Y) : q(Y).
p(X) :- q(X).
#show p/1. #show q/1.

%% { "options": ["0"]
%% , "solutions": [["p(1)", "q(1)"], ["p(2)", "q(2)"]] }
