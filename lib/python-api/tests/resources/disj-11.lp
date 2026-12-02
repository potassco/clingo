% conditions of disjunction elements can be negative literals
{ r(1..2) }.
q(1) : not r(1) | q(2) : not r(2).

#show q/1.
#show r/1.

%% { "options": ["0"]
%% , "solutions": [["q(1)"], ["q(1)", "r(2)"], ["q(2)"], ["q(2)", "r(1)"]] }
