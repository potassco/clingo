% a projected atom first used by a negative literal before the fact it is
% projected from is imported still needs its projection rule
d(0..1).
c(X,W) :- d(X); d(W); #false : X < W, not c(X,_).

#show c/2.

%% { "options": ["0", "--project-anonymous"]
%% , "solutions": [["c(0,0)", "c(0,1)", "c(1,0)", "c(1,1)"]] }
