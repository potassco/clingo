% a tautological element does not make its conclusion support itself
q(1) :- q(1) : q(1), q(2).
q(2) :- q(1).

%% { "options": ["0"]
%% , "solutions": [["q(1)", "q(2)"]] }
