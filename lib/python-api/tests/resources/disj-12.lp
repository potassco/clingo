% elements of disjunctions can be satisfied by atoms derived elsewhere
{ r }.
q(1).
q(2).
q(1) : r | q(2) : r.
:- not r.

%% { "options": ["0"]
%% , "solutions": [["r", "q(1)", "q(2)"]] }
