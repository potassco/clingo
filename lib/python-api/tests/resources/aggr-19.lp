%% { "options": ["0"]
%% , "solutions": [["q"],
%%                 ["p(1)"]] }
{ p(1) }.
q :- #max { X : p(X) } < 0.
