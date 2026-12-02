#pragma once
#include <cstddef>
namespace freeink::ime {
// Slots are in touch order, independent of the physical keyboard matrix.
// Empty breaks start a new row. The first nine-key slot is punctuation.
inline const char* const* keys(unsigned layout,bool symbols,bool shifted,bool english){
  static constexpr const char* q[]={"q","w","e","r","t","y","u","i","o","p","","a","s","d","f","g","h","j","k","l","","z","x","c","v","b","n","m",nullptr};
  static constexpr const char* upper[]={"Q","W","E","R","T","Y","U","I","O","P","","A","S","D","F","G","H","J","K","L","","Z","X","C","V","B","N","M",nullptr};
  static constexpr const char* half[]={"qw","er","ty","ui","op","","as","df","gh","jk","l","","zx","cv","bn","m",nullptr};
  static constexpr const char* eighteen[]={"q","we","r","ty","u","io","p","","a","sd","f","gh","j","kl","","z","xc","v","bn","m",nullptr};
  static constexpr const char* nine[]={".","abc","def","","ghi","jkl","mno","","pqrs","tuv","wxyz",nullptr};
  static constexpr const char* num[]={"1","2","3","4","5","6","7","8","9","0","",",",".","?","!","'","-","_","/","@","#","","，","。","？","！","（","）","：","；","、",nullptr};
  static constexpr const char* more[]={"+","=","*","%","&","^","$","~","|","\\","","[","]","{","}","(",")","<",">",":",";","","\"","`","《","》","「","」","“","”",nullptr};
  if(symbols)return shifted?more:num;
  if(english)return shifted?upper:q;
  switch(layout%4){case 1:return half;case 2:return eighteen;case 3:return nine;default:return q;}
}
}
