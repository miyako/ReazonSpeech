// Just enough of the 4D language for readable listings.
export default {
  name: '4d', scopeName: 'source.4d',
  patterns: [
    { name: 'comment.line', match: '//.*$' },
    { name: 'string.quoted', begin: '"', end: '"', patterns: [{ name: 'constant.character.escape', match: '\\\\.' }] },
    { name: 'keyword.control', match: '\\b(If|Else|End if|For each|End for each|Repeat|Until|While|End while|Case of|End case|var|return)\\b|#DECLARE' },
    { name: 'variable.other', match: '\\$[A-Za-z0-9_]+' },
    { name: 'entity.name.type', match: '\\b(cs|4D)\\.[A-Za-z0-9_.]+|\\b(Object|Text|Collection|Integer|Boolean)\\b' },
    { name: 'entity.name.function', match: '\\.[a-zA-Z]+(?=\\()|\\bSpeech_[A-Za-z]+' },
    { name: 'constant.numeric', match: '\\b[0-9]+\\b' },
    { name: 'keyword.operator', match: ':=|->' },
  ],
};
