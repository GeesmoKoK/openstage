#pragma once
namespace osg::ui {
void keepAwake(bool on);   // while on, the system neither blanks nor locks the screen; ends with the program
bool staysAwake();         // what was asked for last
}
