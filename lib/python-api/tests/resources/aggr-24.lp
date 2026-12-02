% elements propagated before the guards of a head aggregate match
p(1).
q(2) :- p(Y).
2 { q(2) : q(2); p(2) } 2.

%% { "options": ["0"]
%% , "solutions": [["p(1)", "p(2)", "q(2)"]] }
