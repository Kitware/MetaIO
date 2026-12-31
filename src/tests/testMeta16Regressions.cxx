// Regression tests for UTF-8 field values, '%' in directory names, malformed
// headers and data, transforms, arrays, scenes, and image regions.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <new>
#include <sstream>
#include <string>
#include <vector>

#if defined(__SANITIZE_ADDRESS__)
#  define METAIO_TEST_ASAN
#elif defined(__has_feature)
#  if __has_feature(address_sanitizer)
#    define METAIO_TEST_ASAN
#  endif
#endif

#if defined(_WIN32)
#  include <direct.h>
#else
#  include <sys/stat.h>
#  include <unistd.h>
#endif

#include <metaArray.h>
#include <metaBlob.h>
#include <metaContour.h>
#include <metaDTITube.h>
#include <metaEllipse.h>
#include <metaEvent.h>
#include <metaGaussian.h>
#include <metaFEMObject.h>
#include <metaForm.h>
#include <metaImage.h>
#include <metaLandmark.h>
#include <metaLine.h>
#include <metaMesh.h>
#include <metaScene.h>
#include <metaSurface.h>
#include <metaTransform.h>
#include <metaTube.h>
#include <metaTubeGraph.h>

namespace
{

int failures = 0;

void
Check(bool condition, const std::string & what)
{
  std::cout << what << ": " << (condition ? "PASSED" : "FAILED") << '\n';
  if (!condition)
  {
    ++failures;
  }
}

void
MakeDirectory(const char * name)
{
#if defined(_WIN32)
  _mkdir(name);
#else
  mkdir(name, 0777);
#endif
}

MetaImage *
NewRampImage()
{
  const int    dims[3] = { 4, 3, 2 };
  const double spacing[3] = { 1, 1, 1 };
  auto *       image = new MetaImage(3, dims, spacing, MET_UCHAR);
  for (int i = 0; i < 24; ++i)
  {
    image->ElementData(i, i);
  }
  return image;
}

bool
IsRamp(MetaImage & image)
{
  if (image.Quantity() != 24)
  {
    return false;
  }
  for (int i = 0; i < 24; ++i)
  {
    if (image.ElementData(i) != i)
    {
      return false;
    }
  }
  return true;
}

void
TestUtf8FieldValues()
{
  // Split literals keep hex escapes from absorbing the following letters.
  const char * const values[] = {
    "des caract\xC3\xA8" "res sp\xC3\xA9" "ciaux",
    "des caract\xC3\xA8" "res sp\xC3\xA9" "ci\xC3\xB6",
    "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E",
  };
  const char * const names[] = { "Utf8Middle", "Utf8End", "Utf8Only" };
  const char * const fileName = "testMeta16_utf8.mha";

  MetaImage * written = NewRampImage();
  for (int i = 0; i < 3; ++i)
  {
    written->AddUserField(names[i], MET_STRING, static_cast<int>(strlen(values[i])), values[i]);
  }
  const char * const padded = "trailing blanks  \t";
  written->AddUserField("Padded", MET_STRING, static_cast<int>(strlen(padded)), padded);
  Check(written->Write(fileName), "Write UTF-8 user fields");
  delete written;

  // Declared fields are read through the user field path, the rest through
  // the additional field path.
  MetaImage read;
  read.AddUserField(names[0], MET_STRING);
  read.AddUserField("Padded", MET_STRING);
  Check(read.Read(fileName), "Read UTF-8 user fields");

  auto * declared = static_cast<char *>(read.GetUserField(names[0]));
  Check(declared != nullptr && strcmp(declared, values[0]) == 0, "Declared UTF-8 field value");
  delete[] declared;

  auto * trimmed = static_cast<char *>(read.GetUserField("Padded"));
  Check(trimmed != nullptr && strcmp(trimmed, "trailing blanks") == 0, "Trailing ASCII blanks stripped");
  delete[] trimmed;

  for (int i = 1; i < 3; ++i)
  {
    bool found = false;
    for (int f = 0; f < read.GetNumberOfAdditionalReadFields(); ++f)
    {
      if (strcmp(read.GetAdditionalReadFieldName(f), names[i]) == 0)
      {
        found = strcmp(read.GetAdditionalReadFieldValue(f), values[i]) == 0;
      }
    }
    Check(found, std::string("Additional UTF-8 field value ") + names[i]);
  }
}

void
TestPercentInDirectory()
{
  const std::string directory = "testMeta16_2%concentration";
  MakeDirectory(directory.c_str());

  for (const bool compressed : { false, true })
  {
    const std::string suffix = compressed ? " compressed" : "";

    MetaImage * written = NewRampImage();
    written->CompressedData(compressed);
    const std::string single = directory + "/single.mhd";
    Check(written->Write(single.c_str()), "Write into '%' directory" + suffix);
    MetaImage singleRead;
    Check(singleRead.Read(single.c_str()) && IsRamp(singleRead), "Read from '%' directory" + suffix);

    const std::string sliced = directory + "/sliced.mhd";
    const char *      pattern = compressed ? "slice%03d.zraw" : "slice%03d.raw";
    Check(written->Write(sliced.c_str(), pattern), "Write slices into '%' directory" + suffix);
    MetaImage slicedRead;
    Check(slicedRead.Read(sliced.c_str()) && IsRamp(slicedRead), "Read slices from '%' directory" + suffix);
    delete written;
  }
}

void
TestMalformedHeaders()
{
  const std::string prefix = "ObjectType = Image\nNDims = 2\nDimSize = 4 4\nElementType = MET_UCHAR\n";
  // Enough data for a valid header, so that only the header can be rejected.
  const std::string pixels(64, 'p');
  const struct
  {
    const char * name;
    std::string  header;
  } cases[] = {
    { "Long word in slice pattern", prefix + "ElementDataFile = %03d" + std::string(200, 'A') + " 1 4 1\n" },
    { "Many words in slice pattern",
      prefix + "ElementDataFile = %03d seg00000000 seg11111111 seg22222222 seg33333333 seg44444444 "
               "seg55555555 seg66666666 seg77777777 seg88888888 1 4 1\n" },
    { "Oversized matrix",
      "ObjectType = Image\nNDims = 4096\nTransformMatrix = 1 0 0 1\nDimSize = 4 4\nElementType = MET_UCHAR\n"
      "ElementDataFile = LOCAL\n" },
    { "Empty LIST lines", prefix + "ElementDataFile = LIST\n\n\n\n" },
    { "Zero NDims", "ObjectType = Image\nNDims = 0\nDimSize = 4 4\nElementType = MET_UCHAR\nElementDataFile = %03d 1 4 1\n" },
    { "Negative NDims", "ObjectType = Image\nNDims = 2\nDimSize = 4 4\nNDims = -2\nElementType = MET_UCHAR\nElementDataFile = LOCAL\n" + pixels },
    { "Negative DimSize",
      "ObjectType = Image\nNDims = 2\nDimSize = -4 -4\nElementType = MET_UCHAR\nElementDataFile = LOCAL\n" + pixels },
    { "DimSize shorter than a redefined NDims",
      "ObjectType = Image\nNDims = 1\nDimSize = 4\nNDims = 3\nElementType = MET_UCHAR\nElementDataFile = LOCAL\n" + pixels },
    { "Zero ElementNumberOfChannels", prefix + "ElementNumberOfChannels = 0\nElementDataFile = LOCAL\n" + pixels },
    { "Image size overflow",
      "ObjectType = Image\nNDims = 3\nDimSize = 2147483647 2147483647 2147483647\nElementType = MET_UCHAR\n"
      "ElementDataFile = LOCAL\n" },
    { "CompressedDataSize larger than the file",
      prefix + "CompressedData = True\nCompressedDataSize = 1000000000000000\nElementDataFile = LOCAL\n" },
    { "String conversion in slice pattern", prefix + "ElementDataFile = %s%s%s 1 4 1\n" },
    { "Two conversions in slice pattern", prefix + "ElementDataFile = %d%d 1 4 1\n" },
    { "Huge width in slice pattern", prefix + "ElementDataFile = %999999999d 1 4 1\n" },
    { "Zero slice step", prefix + "ElementDataFile = %03d 1 4 0\n" },
    { "Negative slice step", prefix + "ElementDataFile = %03d 1 4 -1\n" },
    { "Negative CompressedDataSize",
      prefix + "CompressedData = True\nCompressedDataSize = -425\nElementDataFile = LOCAL\n" },
  };

  for (const auto & testCase : cases)
  {
    const char * const fileName = "testMeta16_malformed.mha";
    {
      std::ofstream out(fileName, std::ios::binary);
      out << testCase.header;
    }
    MetaImage image;
    Check(!image.Read(fileName), std::string("Reject malformed header: ") + testCase.name);

    for (const unsigned int subSampling : { 1u, 2u })
    {
      MetaImage roi;
      int       indexMin[3] = { 0, 0, 0 };
      int       indexMax[3] = { 3, 3, 0 };
      Check(!roi.ReadROI(indexMin, indexMax, fileName, true, nullptr, subSampling),
            std::string("Reject malformed header in ROI: ") + testCase.name);
    }
  }

  // Two slices, written as slice001.raw and slice002.raw.
  MetaImage * written = NewRampImage();
  Check(written->Write("testMeta16_slices.mhd", "testMeta16_slice%03d.raw"), "Write slices");
  delete written;
  for (const char * const range : { "", " 1", " 1 2", " 1 2 1", " 1 9 1" })
  {
    for (const char * const conversion : { "%03d", "%.3d", "%03ld" })
    {
      const char * const fileName = "testMeta16_slicerange.mhd";
      {
        std::ofstream out(fileName, std::ios::binary);
        out << "ObjectType = Image\nNDims = 3\nDimSize = 4 3 2\nElementType = MET_UCHAR\n"
            << "ElementDataFile = testMeta16_slice" << conversion << ".raw" << range << '\n';
      }
      MetaImage image;
      Check(image.Read(fileName) && IsRamp(image), std::string("Read slice pattern ") + conversion + range);

      MetaImage roi;
      int       indexMin[3] = { 0, 0, 0 };
      int       indexMax[3] = { 3, 2, 1 };
      Check(roi.ReadROI(indexMin, indexMax, fileName) && IsRamp(roi),
            std::string("Read ROI with slice pattern ") + conversion + range);
    }
  }

  int     nWords = 0;
  char ** words = nullptr;
  const std::string longWord(200, 'B');
  MET_StringToWordArray(("short " + longWord).c_str(), &nWords, &words);
  Check(nWords == 2 && strcmp(words[0], "short") == 0 && strlen(words[1]) == METAIO_MAX_WORD_SIZE - 1,
        "MET_StringToWordArray truncates long words");
  for (int i = 0; i < nWords; ++i)
  {
    delete[] words[i];
  }
  delete[] words;

  const struct
  {
    const char * text;
    int          count;
  } spacings[] = { { "", 0 }, { "   ", 0 }, { "a", 1 }, { " a b", 2 }, { "a b  ", 2 }, { "a   b", 2 }, { "  a  b    c ", 3 } };
  for (const auto & spacing : spacings)
  {
    const bool ok = MET_StringToWordArray(spacing.text, &nWords, &words);
    Check(ok && nWords == spacing.count && (nWords == 0 || words[nWords - 1][0] == 'a' + nWords - 1),
          std::string("MET_StringToWordArray splits '") + spacing.text + "'");
    for (int i = 0; i < nWords; ++i)
    {
      delete[] words[i];
    }
    delete[] words;
  }
}

void
TestLongStringFields()
{
  // String header values longer than the char[255] members must be truncated,
  // not copied past them into the following members.
  const std::string longValue(450, 'N');
  {
    std::ofstream out("testMeta16_longstrings.mha", std::ios::binary);
    out << "ObjectType = Image\nNDims = 2\nComment = " << longValue << "\nObjectSubType = " << longValue
        << "\nName = " << longValue << "\nAcquisitionDate = " << longValue
        << "\nDimSize = 2 2\nElementType = MET_UCHAR\nElementDataFile = LOCAL\n";
    out.write("\x01\x02\x03\x04", 4);
  }
  MetaImage    reference;
  MetaImage    image;
  const bool   ok = image.Read("testMeta16_longstrings.mha");
  Check(ok && strlen(image.Name()) == 254 && strlen(image.Comment()) == 254 &&
          strlen(image.ObjectSubTypeName()) == 254 && strlen(image.AcquisitionDate()) == 254,
        "Truncate long string fields");

  {
    std::ofstream out("testMeta16_longform.meta", std::ios::binary);
    out << "ObjectType = Form\nFormTypeName = " << longValue << "\nName = " << longValue << "\nComment = " << longValue
        << '\n';
  }
  MetaForm form;
  form.Read("testMeta16_longform.meta");
  Check(strlen(form.FormTypeName()) == 254 && strlen(form.Name()) == 254 && strlen(form.Comment()) == 254,
        "Truncate long form fields");
  Check(image.GetDoublePrecision() == reference.GetDoublePrecision(), "Long Name leaves following members intact");
}

void
TestLongDTIPointDim()
{
  // A PointDim header value longer than 255 bytes must not overflow a stack buffer.
  std::string pointDim("x y z");
  for (int i = 0; pointDim.size() < 400; ++i)
  {
    pointDim += " t" + std::to_string(i);
  }
  {
    std::ofstream out("testMeta16_longpointdim.tre", std::ios::binary);
    out << "ObjectType = Tube\nObjectSubType = DTI\nNDims = 3\nPointDim = " << pointDim
        << "\nNPoints = 0\nPoints = \n";
  }
  MetaDTITube tube;
  Check(tube.Read("testMeta16_longpointdim.tre") && strlen(tube.PointDim()) == pointDim.size(),
        "Read long DTI PointDim");
}

void
TestLongUnknownKey()
{
  // An unknown header key longer than the 255-byte field name must be truncated.
  const std::string longKey(400, 'K');
  {
    std::ofstream out("testMeta16_longkey.mha", std::ios::binary);
    out << "ObjectType = Image\nNDims = 2\n" << longKey
        << " = v\nDimSize = 2 2\nElementType = MET_UCHAR\nElementDataFile = LOCAL\n";
    out.write("\x01\x02\x03\x04", 4);
  }
  MetaImage  image;
  const bool ok = image.Read("testMeta16_longkey.mha");
  Check(ok && image.GetNumberOfAdditionalReadFields() == 1 && strlen(image.GetAdditionalReadFieldName(0)) == 254 &&
          strcmp(image.GetAdditionalReadFieldValue(0), "v") == 0,
        "Truncate long unknown header key");
}

// Write a header and read it back with the given object type.
template <typename TObject>
bool
ReadText(TObject & object, const std::string & text)
{
  const char * const fileName = "testMeta16_text.meta";
  {
    std::ofstream out(fileName, std::ios::binary);
    out << text;
  }
  return object.Read(fileName);
}

std::string
Repeat(const std::string & word, int count)
{
  std::string result;
  for (int i = 0; i < count; ++i)
  {
    result += word;
  }
  return result;
}

void
TestPointDimColumns()
{
  // One ASCII point with far more columns than the object has members.
  // PointDim is longer than the 255-byte buffers that most objects keep it in.
  const std::string columns = "\nNPoints = 1\nPoints = \n" + Repeat("2 ", 160) + "\n";
  const std::string pointDim = "NDims = 3\nElementType = MET_FLOAT\nPointDim = x y z" + Repeat(" t", 150) + columns;

  MetaTube tube;
  Check(ReadText(tube, "ObjectType = Tube\n" + pointDim) && tube.GetPoints().front()->m_X[2] == 2,
        "Tube with many point columns");
  MetaDTITube dtiTube;
  Check(ReadText(dtiTube, "ObjectType = Tube\nObjectSubType = DTI\nNDims = 3\nPointDim = x y z" + Repeat(" t", 150) + columns) &&
          dtiTube.GetPoints().front()->m_X[2] == 2,
        "DTI tube with many point columns");
  MetaBlob blob;
  Check(ReadText(blob, "ObjectType = Blob\n" + pointDim) && blob.GetPoints().front()->m_X[2] == 2,
        "Blob with many point columns");
  MetaLandmark landmark;
  Check(ReadText(landmark, "ObjectType = Landmark\n" + pointDim) && landmark.GetPoints().front()->m_X[2] == 2,
        "Landmark with many point columns");
  MetaSurface surface;
  Check(ReadText(surface, "ObjectType = Surface\n" + pointDim) && surface.GetPoints().front()->m_X[2] == 2,
        "Surface with many point columns");
  MetaTubeGraph graph;
  Check(ReadText(graph, "ObjectType = TubeGraph\nNDims = 3\nPointDim = r p" + Repeat(" t", 117) + " txx" + columns) &&
          graph.GetPoints().front()->m_R == 2,
        "Tube graph without node column and with truncated tensor");

  MetaTubeGraph longGraph;
  Check(ReadText(longGraph, "ObjectType = TubeGraph\nNDims = 3\nPointDim = r p" + Repeat(" t", 150) + columns) &&
          strlen(longGraph.PointDim()) == 254,
        "Truncate tube graph PointDim");
  MetaLine line;
  Check(ReadText(line, "ObjectType = Line\n" + pointDim) && strlen(line.PointDim()) == 254, "Truncate line PointDim");
  MetaMesh mesh;
  ReadText(mesh,
           "ObjectType = Mesh\nNDims = 3\nPointType = MET_FLOAT\nPointDataType = MET_FLOAT\nCellDataType = MET_FLOAT\n"
           "NCellTypes = 0\nPointDim = ID x y" + Repeat(" t", 150) + "\nNPoints = 1\nPoints = \n1 2 3 4\n");
  Check(mesh.GetPoints().size() == 1 && mesh.GetPoints().front()->m_X[2] == 4, "Mesh with long PointDim");
  MetaContour longContour;
  Check(ReadText(longContour,
                 "ObjectType = Contour\nNDims = 3\nClosed = 0\nControlPointDim = id" + Repeat(" t", 150) +
                   "\nNControlPoints = 1\nControlPoints = \n" + Repeat("2 ", 160) +
                   "\nInterpolation = MET_EXPLICIT\nInterpolatedPointDim = id" + Repeat(" t", 150) +
                   "\nNInterpolatedPoints = 1\nInterpolatedPoints = \n" + Repeat("2 ", 160) + "\n") &&
          strlen(longContour.ControlPointDim()) == 254 && strlen(longContour.InterpolatedPointDim()) == 254,
        "Truncate contour point dimensions");

  MetaTube tube1D;
  Check(ReadText(tube1D, "ObjectType = Tube\nNDims = 1\nPointDim = id x r\nNPoints = 1\nPoints = \n1 2 3\n") &&
          tube1D.GetPoints().front()->m_X[0] == 2,
        "Read 1D tube");
  for (const char * const column : { "y", "ty", "v1y", "v2y" })
  {
    MetaTube tubeY;
    Check(!ReadText(tubeY,
                    std::string("ObjectType = Tube\nNDims = 1\nPointDim = id x ") + column +
                      "\nNPoints = 1\nPoints = \n1 2 3\n"),
          std::string("Reject 1D tube with column ") + column);
  }
  MetaLine line0D;
  Check(!ReadText(line0D,
                  "ObjectType = Line\nNDims = 0\nElementType = MET_FLOAT\nPointDim = x\nNPoints = 1\nPoints = \n1 2 3 4\n"),
        "Reject 0D line point");

  // The default PointDim names z, which a 2D point does not have.
  MetaBlob blob2D;
  Check(ReadText(blob2D,
                 "ObjectType = Blob\nNDims = 2\nElementType = MET_FLOAT\nPointDim = x y z red green blue alpha\n"
                 "NPoints = 1\nPoints = \n1 2 3 4 5 6 7\n") &&
          blob2D.GetPoints().front()->m_X[1] == 2,
        "2D blob with a z column");

  MetaContour contour;
  Check(!ReadText(contour,
                  "ObjectType = Contour\nNDims = 3\nClosed = 0\nControlPointDim = id x\nNControlPoints = 1\nControlPoints = \n1 2\n"
                  "Interpolation = MET_NO_INTERPOLATION\n"),
        "Reject contour with too few point columns");

  // Text that is not a number sets failbit but not eofbit; this must not hang.
  MetaBlob garbage;
  Check(!ReadText(garbage, "ObjectType = Blob\nNDims = 3\nElementType = MET_FLOAT\nPointDim = x y z\nNPoints = 1\nPoints = \n?? ?? ??\n"),
        "Reject unparsable point text");
}

void
TestFixedSizeMembers()
{
  // Array lengths follow the NDims value in effect when the array is read, so
  // a later, smaller NDims must not leave the longer length unchecked.
  const std::string redefined = "NDims = 4000\nCenterOfRotation = " + Repeat("3 ", 4000) +
                                "\nGridSpacing = " + Repeat("3 ", 4000) + "\nNDims = 3\n";
  MetaTransform transform;
  Check(ReadText(transform, "ObjectType = Transform\n" + redefined + "Order = 1\nNParameters = 1\nParameters = \n1\n") &&
          transform.CenterOfRotation()[2] == 3 && transform.GridSpacing()[2] == 3 && transform.GridSpacing()[3] == 1,
        "Bound arrays when NDims is redefined");

  MetaImage image;
  Check(ReadText(image,
                 "ObjectType = Image\nNDims = 1\nElementSize = 5\nSequenceID = 5\nNDims = 2\nDimSize = 2 2\n"
                 "ElementType = MET_UCHAR\nElementDataFile = LOCAL\n0123") &&
          image.ElementSize()[0] == 5 && image.ElementSize()[1] == 1 && image.SequenceID(1) == 0,
        "Ignore image array values that the header does not have");

  MetaMesh mesh;
  ReadText(mesh,
           "ObjectType = Mesh\nNDims = 10\nPointType = MET_FLOAT\nPointDataType = MET_FLOAT\nCellDataType = MET_FLOAT\n"
           "NCellTypes = 0\nPointDim = ID x y ...\nNPoints = 1\nPoints = \n1 2 3 4 5 6 7 8 9 10 11\n");
  Check(mesh.GetPoints().size() == 1 && mesh.GetPoints().front()->m_X[9] == 11, "Read 10D mesh point");

  MetaFEMObject fem;
  Check(!ReadText(fem, "ObjectType = FEMObject\nNDims = 3\nElementDataFile = LOCAL\n<Node>\n0\n40 " + Repeat("1 ", 40) + "\n"),
        "Reject FEM node with too many coordinates");
}

// The bytes of the values in the given order, whatever the order of this system is.
template <typename TValue>
std::string
ToBytes(const std::vector<TValue> & values, bool msb)
{
  std::string bytes;
  for (const TValue value : values)
  {
    char element[sizeof(TValue)];
    memcpy(element, &value, sizeof(value));
    if (msb != MET_SystemByteOrderMSB())
    {
      std::reverse(element, element + sizeof(value));
    }
    bytes.append(element, sizeof(value));
  }
  return bytes;
}

// Write two binary points as the given element type and read them back.
template <typename TObject, typename TPoint>
bool
RoundTripPoints(MET_ValueEnumType elementType)
{
  const char * const fileName = "testMeta16_points.meta";
  TObject            written(3);
  written.BinaryData(true);
  written.ElementType(elementType);
  for (int p = 0; p < 2; ++p)
  {
    auto * point = new TPoint(3);
    for (int d = 0; d < 3; ++d)
    {
      point->m_X[d] = static_cast<float>(10 * p + d + 1);
    }
    written.GetPoints().push_back(point);
  }
  if (!written.Write(fileName))
  {
    return false;
  }

  TObject read;
  if (!read.Read(fileName) || read.GetPoints().size() != 2)
  {
    return false;
  }
  return read.GetPoints().front()->m_X[2] == 3 && read.GetPoints().back()->m_X[0] == 11 &&
         read.GetPoints().back()->m_X[2] == 13;
}

void
TestPointElementTypes()
{
  for (const auto elementType : { MET_FLOAT, MET_DOUBLE, MET_SHORT, MET_UCHAR, MET_INT, MET_FLOAT_ARRAY, MET_FLOAT_MATRIX })
  {
    const std::string suffix = std::string(" points stored as ") + MET_ValueTypeName[elementType];
    Check(RoundTripPoints<MetaLine, LinePnt>(elementType), "Line" + suffix);
    Check(RoundTripPoints<MetaSurface, SurfacePnt>(elementType), "Surface" + suffix);
    Check(RoundTripPoints<MetaBlob, BlobPnt>(elementType), "Blob" + suffix);
    Check(RoundTripPoints<MetaLandmark, LandmarkPnt>(elementType), "Landmark" + suffix);
    Check(RoundTripPoints<MetaDTITube, DTITubePnt>(elementType), "DTI tube" + suffix);

    MetaTubeGraph graph(3);
    graph.BinaryData(true);
    graph.ElementType(elementType);
    for (int p = 0; p < 2; ++p)
    {
      auto * point = new TubeGraphPnt(3);
      point->m_GraphNode = p + 5;
      point->m_T[8] = static_cast<float>(p + 7);
      graph.GetPoints().push_back(point);
    }
    MetaTubeGraph graphRead;
    Check(graph.Write("testMeta16_graph.meta") && graphRead.Read("testMeta16_graph.meta") &&
            graphRead.GetPoints().size() == 2 && graphRead.GetPoints().front()->m_GraphNode == 5 &&
            graphRead.GetPoints().back()->m_GraphNode == 6 && graphRead.GetPoints().back()->m_T[8] == 8,
          "Tube graph" + suffix);
  }

  // float cannot represent this id.
  for (const auto elementType : { MET_INT, MET_DOUBLE })
  {
    MetaTubeGraph graph(3);
    graph.BinaryData(true);
    graph.ElementType(elementType);
    graph.GetPoints().push_back(new TubeGraphPnt(3));
    graph.GetPoints().back()->m_GraphNode = 16777217;
    MetaTubeGraph graphRead;
    Check(graph.Write("testMeta16_graph.meta") && graphRead.Read("testMeta16_graph.meta") &&
            graphRead.GetPoints().size() == 1 && graphRead.GetPoints().front()->m_GraphNode == 16777217,
          std::string("Large tube graph id stored as ") + MET_ValueTypeName[elementType]);
  }

  for (const bool msb : { false, true })
  {
    const std::string suffix = msb ? " big-endian tube graph" : " little-endian tube graph";
    MetaTubeGraph     graph;
    Check(ReadText(graph,
                   std::string("ObjectType = TubeGraph\nNDims = 3\nBinaryData = True\nBinaryDataByteOrderMSB = ") +
                     (msb ? "True" : "False") + "\nPointDim = Node r p\nNPoints = 2\nPoints = \n" +
                     ToBytes<float>({ 1, 2.5F, 3, 4, 5.5F, 6 }, msb) + "\n") &&
            graph.GetPoints().size() == 2 && graph.GetPoints().front()->m_R == 2.5F &&
            graph.GetPoints().back()->m_GraphNode == 4,
          "Read" + suffix);
    graph.PointDim("Node r p txx txy txz tyx tyy tyz tzx tzy tzz");
    graph.BinaryData(true);
    MetaTubeGraph graphRead;
    Check(graph.Write("testMeta16_graph.meta") && graphRead.Read("testMeta16_graph.meta") &&
            graphRead.BinaryDataByteOrderMSB() == msb && graphRead.GetPoints().size() == 2 &&
            graphRead.GetPoints().back()->m_R == 5.5F,
          "Rewrite" + suffix);
  }

  // MetaTube has no ElementType setter, so build the file by hand.
  MetaTube     doubleTube;
  Check(ReadText(doubleTube,
                 "ObjectType = Tube\nNDims = 3\nBinaryData = True\nPointDim = x y z\nElementType = MET_DOUBLE\n"
                 "NPoints = 2\nPoints = \n" +
                   ToBytes<double>({ 1, 2, 3, 11, 12, 13 }, false) + "\n") &&
          doubleTube.GetPoints().size() == 2 && doubleTube.GetPoints().back()->m_X[2] == 13,
        "Tube points stored as MET_DOUBLE");
  doubleTube.BinaryData(true);
  MetaTube doubleTubeRead;
  Check(doubleTube.Write("testMeta16_tube.meta") && doubleTubeRead.Read("testMeta16_tube.meta") &&
          doubleTubeRead.GetPoints().size() == 2 && doubleTubeRead.GetPoints().front()->m_X[0] == 1 &&
          doubleTubeRead.GetPoints().back()->m_X[2] == 13,
        "Rewrite tube points stored as MET_DOUBLE");

  const std::string header = "ObjectType = Line\nNDims = 3\nBinaryData = True\nPointDim = x y z v1x v1y v1z\n";
  MetaLine          unknownType;
  Check(!ReadText(unknownType, header + "ElementType = MET_STRING\nNPoints = 1\nPoints = \n" + Repeat("0", 100)),
        "Reject non-numeric point type");
  MetaLine tooManyPoints;
  Check(!ReadText(tooManyPoints, header + "ElementType = MET_FLOAT\nNPoints = 2000000000\nPoints = \n" + Repeat("0", 100)),
        "Reject point count larger than the file");
  MetaDTITube tooFewColumns;
  Check(!ReadText(tooFewColumns,
                  "ObjectType = Tube\nObjectSubType = DTI\nNDims = 3\nBinaryData = True\nPointDim = x y z tensor7\n"
                  "NPoints = 1\nPoints = \n" +
                    Repeat("0", 16)),
        "Reject DTI tube without tensor columns");
}

// Without initialization, these can pass by chance, except with AddressSanitizer or valgrind.
void
TestNewPointsAreZero()
{
  const auto isZero = [](float value) { return value == 0; };

  const TubeGraphPnt graphPoint(3);
  Check(std::all_of(graphPoint.m_T, graphPoint.m_T + 9, isZero), "Transform of a new tube graph point");

  const ContourInterpolatedPnt contourPoint(3);
  Check(std::all_of(contourPoint.m_X, contourPoint.m_X + 3, isZero), "Coordinates of a new interpolated point");

  const LinePnt linePoint(1);
  Check(isZero(linePoint.m_X[0]), "Coordinate of a new 1D line point");
}

void
TestMeshAndContourCounts()
{
  const std::string header = "ObjectType = Mesh\nNDims = 3\nBinaryData = True\nPointType = MET_FLOAT\n"
                             "PointDataType = MET_FLOAT\nCellDataType = MET_FLOAT\nNCellTypes = 0\nPointDim = ID x y ...\n";
  const std::string noPoints = header + "NPoints = 0\nPoints = \n";
  const std::string zeros(16, '\0');

  MetaMesh points;
  Check(!ReadText(points, header + "NPoints = 268435457\nPoints = \n" + zeros), "Reject overflowing mesh NPoints");
  MetaMesh links;
  Check(!ReadText(links, noPoints + "NCellLinks = 50\nCellLinksSize = 4\nCellLinks = \n" + zeros + "\n"),
        "Reject mesh NCellLinks larger than its data");
  MetaMesh pointData;
  Check(!ReadText(pointData, noPoints + "NPointData = 50\nPointDataSize = 16\nPointData = \n" + zeros + "\n"),
        "Reject mesh NPointData larger than its data");
  MetaMesh cellData;
  Check(!ReadText(cellData, noPoints + "NCellData = 50\nCellDataSize = 16\nCellData = \n" + zeros + "\n"),
        "Reject mesh NCellData larger than its data");

  // The remaining counts wrap around to the size of the data in 32-bit arithmetic.
  MetaMesh cells;
  Check(!ReadText(cells,
                  "ObjectType = Mesh\nNDims = 3\nBinaryData = True\nPointType = MET_FLOAT\nPointDataType = MET_FLOAT\n"
                  "CellDataType = MET_FLOAT\nNCellTypes = 1\nPointDim = ID x y ...\nNPoints = 0\nPoints = \n"
                  "CellType = VRTX\nNCells = 536870913\nCells = \n" +
                    std::string(8, '\0')),
        "Reject overflowing mesh NCells");

  const std::string contour = "ObjectType = Contour\nNDims = 3\nBinaryData = True\nClosed = 0\n"
                              "ControlPointDim = id x y z xp yp zp v1 v2 v3 r g b a\nNControlPoints = ";
  MetaContour controlPoints;
  Check(!ReadText(controlPoints, contour + "76695845\nControlPoints = \n" + std::string(24, '\0')),
        "Reject overflowing contour NControlPoints");
  MetaContour interpolatedPoints;
  Check(!ReadText(interpolatedPoints,
                  contour + "0\nControlPoints = \nInterpolation = MET_EXPLICIT\nInterpolatedPointDim = id x y z r g b a\n"
                            "NInterpolatedPoints = 134217729\nInterpolatedPoints = \n" +
                    std::string(32, '\0')),
        "Reject overflowing contour NInterpolatedPoints");
}

bool
ConstructorThrows(const int * dimSize, const double * spacing)
{
  try
  {
    MetaImage image(3, dimSize, spacing, MET_UCHAR);
  }
  catch (const std::bad_alloc &)
  {
    return true;
  }
  return false;
}

void
TestImpossibleImageSizes()
{
  // The constructors report an impossible size by throwing.
  const double spacing[3] = { 1, 1, 1 };
  const int    negative[3] = { 4, -3, 2 };
  Check(ConstructorThrows(negative, spacing), "Constructor rejects negative size");
#if !defined(METAIO_TEST_ASAN) // which aborts on such a large allocation
  const int huge[3] = { 100000, 100000, 100000 };
  Check(ConstructorThrows(huge, spacing), "Constructor reports failed allocation");
  MetaImage hugeImage;
  Check(!ReadText(hugeImage,
                  "ObjectType = Image\nNDims = 3\nDimSize = 99999 99999 99999\nElementType = MET_UCHAR\n"
                  "ElementDataFile = LOCAL\n") &&
          hugeImage.Quantity() == 0,
        "Reject image that does not fit in memory");
#endif
}

void
TestSliceRanges()
{
  // TestMalformedHeaders wrote these slice files, so only the range can be rejected.
  const std::string slices = "ObjectType = Image\nNDims = 3\nDimSize = 4 3 2\nElementType = MET_UCHAR\n"
                             "ElementDataFile = testMeta16_slice%03d.raw ";
  for (const char * const range : { "1 1 1", "2 1 1", "2 1", "1 2 2", "1 2 0", "2 2 -1", "1e300", "2147483647", "1 1e300 1" })
  {
    MetaImage image;
    Check(!ReadText(image, slices + range + '\n'), std::string("Reject slice range ") + range);
  }

  // Slice numbers near the limits of int must not wrap around.
  const char * const farSlices[] = { "testMeta16_far0.raw", "testMeta16_far2000000000.raw", "testMeta16_far-294967296.raw" };
  for (const char * const farSlice : farSlices)
  {
    std::ofstream(farSlice, std::ios::binary) << std::string(12, 'f');
  }
  for (const char * const range : { "0 0 2000000000", "2000000000 0 2000000000" })
  {
    const char * const fileName = "testMeta16_far.mhd";
    std::ofstream(fileName, std::ios::binary)
      << "ObjectType = Image\nNDims = 3\nDimSize = 4 3 2\nElementType = MET_UCHAR\n"
      << "ElementDataFile = testMeta16_far%d.raw " << range << '\n';
    MetaImage roi;
    int       indexMin[3] = { 0, 0, 0 };
    int       indexMax[3] = { 3, 2, 1 };
    const bool ok = roi.ReadROI(indexMin, indexMax, fileName);
    Check(ok == (range[0] == '0') && (!ok || roi.ElementData(23) == 'f'), std::string("Read ROI with slice range ") + range);
  }
}

void
TestShortCompressedData()
{
  // The compressed data is complete, but holds fewer pixels than DimSize asks for.
  std::streamoff        compressedSize = 0;
  const unsigned char   pixels[100] = {};
  const unsigned char * compressed = MET_PerformCompression(pixels, sizeof(pixels), &compressedSize, 2);
  const char * const    fileName = "testMeta16_shortcompressed.mha";
  {
    std::ofstream out(fileName, std::ios::binary);
    out << "ObjectType = Image\nNDims = 2\nBinaryData = True\nCompressedData = True\nCompressedDataSize = " << compressedSize
        << "\nDimSize = 64 64\nElementType = MET_UCHAR\nElementDataFile = LOCAL\n";
    out.write(reinterpret_cast<const char *>(compressed), compressedSize);
  }
  delete[] compressed;

  MetaImage image;
  Check(!image.Read(fileName), "Reject short compressed data");
  MetaImage roi;
  int       indexMin[2] = { 0, 0 };
  int       indexMax[2] = { 63, 63 };
  Check(!roi.ReadROI(indexMin, indexMax, fileName), "Reject short compressed data in ROI");
}

void
TestTransformParameters()
{
  const double  first[3] = { 1, 2, 3 };
  const double  second[2] = { 4, 5 };
  MetaTransform transform(3);
  transform.Parameters(3, first);
  transform.Parameters(2, second);
  Check(transform.NParameters() == 2 && transform.Parameters()[1] == 5, "Replace transform parameters");

  MetaTransform transformRead;
  Check(transform.Write("testMeta16_transform.tfm") && transformRead.Read("testMeta16_transform.tfm") &&
          transformRead.NParameters() == 2 && transformRead.Parameters()[1] == 5,
        "Write and read transform parameters");

  const double values[3] = { 1.5, -300, 1e100 };
  transform.Parameters(3, values);
  transform.BinaryData(true);
  MetaTransform binaryRead;
  Check(transform.Write("testMeta16_transform.tfm") && binaryRead.Read("testMeta16_transform.tfm") &&
          binaryRead.NParameters() == 3 && binaryRead.Parameters()[0] == 1.5 && binaryRead.Parameters()[1] == -300 &&
          binaryRead.Parameters()[2] == 1e100,
        "Write and read binary transform parameters");

  for (const bool msb : { false, true })
  {
    const std::string suffix = msb ? " big-endian transform" : " little-endian transform";
    MetaTransform     read;
    Check(ReadText(read,
                   std::string("ObjectType = Transform\nNDims = 3\nBinaryData = True\nBinaryDataByteOrderMSB = ") +
                     (msb ? "True" : "False") + "\nElementType = MET_DOUBLE\nNParameters = 2\nParameters = \n" +
                     ToBytes<double>({ 2.5, -300 }, msb) + "\n") &&
            read.NParameters() == 2 && read.Parameters()[0] == 2.5 && read.Parameters()[1] == -300,
          "Read" + suffix);
    transform.BinaryDataByteOrderMSB(msb);
    MetaTransform writtenRead;
    Check(transform.Write("testMeta16_transform.tfm") && writtenRead.Read("testMeta16_transform.tfm") &&
            writtenRead.BinaryDataByteOrderMSB() == msb && writtenRead.NParameters() == 3 &&
            writtenRead.Parameters()[1] == -300,
          "Write and read" + suffix);
  }

  for (const char * const count : { "3", "2000000000", "4000000000", "-1" })
  {
    for (const char * const binary : { "False", "True" })
    {
      MetaTransform truncated;
      Check(!ReadText(truncated, std::string("ObjectType = Transform\nNDims = 3\nBinaryData = ") + binary +
                                   "\nNParameters = " + count + "\nParameters = \n1 2\n"),
            std::string("Reject transform with NParameters = ") + count + ", BinaryData = " + binary);
    }
  }

  // Earlier versions had no ElementType, and stored the first byte only.
  const std::string binaryHeader = "ObjectType = Transform\nNDims = 3\nBinaryData = True\nBinaryDataByteOrderMSB = False\n";
  std::string       oldValues(24, '\x55');
  oldValues[0] = 1;
  oldValues[8] = 0;
  oldValues[16] = -3;
  MetaTransform oldRead;
  Check(ReadText(oldRead, binaryHeader + "NParameters = 3\nParameters = \n" + oldValues + '\n') && oldRead.NParameters() == 3 &&
          oldRead.Parameters()[0] == 1 && oldRead.Parameters()[1] == 0 && oldRead.Parameters()[2] == -3,
        "Read binary transform of an earlier version");
  MetaTransform otherType;
  Check(!ReadText(otherType, binaryHeader + "ElementType = MET_FLOAT\nNParameters = 3\nParameters = \n" + oldValues + '\n'),
        "Reject binary transform with another ElementType");

  MetaTransform negativeOrder;
  Check(!ReadText(negativeOrder, "ObjectType = Transform\nNDims = 3\nOrder = -1\nNParameters = 2\nParameters = \n1 2\n"),
        "Reject transform with a negative Order");
}

template <typename TObject>
void
CheckTruncated(const std::string & type, const std::string & header, int count, const std::string & after = "\n")
{
  std::string values;
  for (int i = 1; i < count; ++i)
  {
    values += "1 ";
  }
  TObject complete;
  Check(ReadText(complete, "ObjectType = " + type + '\n' + header + values + "1 " + after), "Read complete " + type);
  TObject truncated;
  Check(!ReadText(truncated, "ObjectType = " + type + '\n' + header + values + after), "Reject truncated " + type);
}

void
TestTruncatedText()
{
  // The complete text is read, and it is rejected without its last value.
  const std::string dims3 = "NDims = 3\nBinaryData = False\n";
  const std::string typed = dims3 + "ElementType = MET_FLOAT\n";
  CheckTruncated<MetaBlob>("Blob", typed + "PointDim = x y z red green blue alpha\nNPoints = 2\nPoints = \n", 14);
  CheckTruncated<MetaLandmark>("Landmark", typed + "PointDim = x y z red green blue alpha\nNPoints = 2\nPoints = \n", 14);
  CheckTruncated<MetaSurface>("Surface", typed + "PointDim = x y z v1 v2 v3 r g b a\nNPoints = 2\nPoints = \n", 20);
  CheckTruncated<MetaLine>("Line", typed + "PointDim = x y z\nNPoints = 2\nPoints = \n", 26);
  CheckTruncated<MetaTube>("Tube", dims3 + "PointDim = x y z r\nNPoints = 2\nPoints = \n", 8);
  CheckTruncated<MetaTubeGraph>("TubeGraph", dims3 + "PointDim = Node r p\nNPoints = 2\nPoints = \n", 6);
  CheckTruncated<MetaDTITube>(
    "Tube", dims3 + "PointDim = x y z tensor1 tensor2 tensor3 tensor4 tensor5 tensor6\nNPoints = 2\nPoints = \n", 18);
  const std::string control = dims3 + "Closed = 0\nControlPointDim = id x y z xp yp zp v1 v2 v3 r g b a\nNControlPoints = 1\nControlPoints = \n";
  CheckTruncated<MetaContour>("Contour", control, 14);
  const std::string explicitPoints = control + "1 2 3 4 5 6 7 8 9 10 11 12 13 14 \nInterpolation = MET_EXPLICIT\n";
  CheckTruncated<MetaContour>(
    "Contour", explicitPoints + "InterpolatedPointDim = id x y z r g b a\nNInterpolatedPoints = 1\nInterpolatedPoints = \n", 8);
  MetaContour contour;
  Check(ReadText(contour, "ObjectType = Contour\n" + explicitPoints), "Read Contour without interpolated points");
  Check(!ReadText(contour, "ObjectType = Contour\n" + explicitPoints + "InterpolatedPointDim = id x y z r g b a\n"),
        "Reject Contour with a truncated second header");

  const std::string mesh = dims3 + "PointType = MET_FLOAT\nPointDataType = MET_FLOAT\nCellDataType = MET_FLOAT\nNCellTypes = 1\n"
                                   "PointDim = ID x y z\nNPoints = 1\nPoints = \n";
  CheckTruncated<MetaMesh>("Mesh", mesh, 4, "\nCellType = VTX\nNCells = 1\nCells = \n0 0 \n");
  const std::string cells = mesh + "0 1 2 3 \nCellType = VTX\nNCells = 1\nCells = \n";
  CheckTruncated<MetaMesh>("Mesh", cells, 2);
  CheckTruncated<MetaMesh>("Mesh", cells + "0 0 \nNCellLinks = 1\nCellLinks = \n0 2 ", 2);
  MetaMesh badLinks;
  Check(!ReadText(badLinks, "ObjectType = Mesh\n" + cells + "0 0 \nNCellLinks = 1\nCellLinks = \n0 -1 \n"),
        "Reject negative cell link count");

  for (const char * const count : { "-1", "3000000000", "1e300", "nan" })
  {
    MetaLine line;
    Check(!ReadText(line, "ObjectType = Line\n" + typed + "PointDim = x\nNPoints = " + count + "\nPoints = \n"),
          std::string("Reject NPoints = ") + count);
  }
  // Rows without columns would be added without reading any data.
  for (const char * const binary : { "False", "True" })
  {
    MetaTube tube;
    Check(!ReadText(tube, std::string("ObjectType = Tube\nNDims = 3\nBinaryData = ") + binary +
                            "\nPointDim =  \nNPoints = 2000000000\nPoints = \n"),
          std::string("Reject points without columns, BinaryData = ") + binary);
  }
}

bool
ReadArray(MetaArray & array, const std::string & text)
{
  const char * const fileName = "testMeta16_array.mva";
  std::ofstream(fileName, std::ios::binary) << "ObjectType = Array\n" << text;
  // The array frees its data.
  return array.Read(fileName, true, nullptr, true);
}

void
TestArrays()
{
  const std::string local = "\nElementDataFile = LOCAL\n";
  const std::string header = "Length = 3\nElementType = MET_FLOAT\nBinaryData = ";
  MetaArray         array;
  Check(ReadArray(array, header + "False" + local + "1 2 3\n") && array.ElementData(2) == 3, "Read ASCII array");
  MetaArray named;
  Check(ReadArray(named, "NDims = 3\nElementType = MET_FLOAT\nBinaryData = False" + local + "1 2 3\n") && named.Length() == 3,
        "Read array with NDims as its length");
  MetaArray truncated;
  Check(!ReadArray(truncated, header + "False" + local + "1 2\n"), "Reject truncated ASCII array");
  // A value too small to be normalized must not stand in for the missing ones.
  MetaArray truncatedTiny;
  Check(!ReadArray(truncatedTiny, "Length = 6\nElementType = MET_DOUBLE\nBinaryData = False" + local + "1 1e-310\n"),
        "Reject ASCII array truncated after a tiny value");
  MetaArray truncatedBinary;
  Check(!ReadArray(truncatedBinary, header + "True" + local + "12345678"), "Reject truncated binary array");

  for (const char * const value : { "nan", "-inf" })
  {
    const std::string values = std::string("\nBinaryData = False") + local + "1 " + value + " \n";
    MetaArray         integerArray;
    Check(!ReadArray(integerArray, "Length = 2\nElementType = MET_INT" + values), std::string("Reject integer array with ") + value);
    MetaArray floatArray;
    Check(ReadArray(floatArray, "Length = 2\nElementType = MET_DOUBLE" + values) && !std::isfinite(floatArray.ElementData(1)),
          std::string("Read array with ") + value);
  }

  for (const char * const size : { "Length = -1", "NDims = -1", "Length = 1073741825", "Length = 1e300",
                                   "Length = 65536\nElementNumberOfChannels = 65536", "Length = 3\nElementNumberOfChannels = 0",
                                   "Length = 3\nElementNumberOfChannels = -1" })
  {
    MetaArray badSize;
    Check(!ReadArray(badSize, std::string(size) + "\nElementType = MET_FLOAT\nBinaryData = False" + local + "1 2 3 4 5 6 7 8 \n"),
          std::string("Reject array with ") + size);
  }

  for (const char * const type : { "MET_STRING", "MET_NONE", "MET_OTHER", "MET_UNKNOWN" })
  {
    const std::string values = std::string("\nElementType = ") + type + "\nBinaryData = False" + local + "123456789 123456789 \n";
    MetaArray         typedArray;
    Check(!ReadArray(typedArray, "Length = 2" + values), std::string("Reject array of ") + type);
  }
}

template <typename TObject, typename TPoint>
bool
RoundTrip2D()
{
  const char * const fileName = "testMeta16_points.meta";
  TObject            written(2);
  for (int p = 0; p < 2; ++p)
  {
    auto * point = new TPoint(2);
    point->m_X[0] = static_cast<float>(10 * p + 1);
    point->m_X[1] = static_cast<float>(10 * p + 2);
    written.GetPoints().push_back(point);
  }
  TObject read;
  return written.Write(fileName) && read.Read(fileName) && read.GetPoints().size() == 2 &&
         read.GetPoints().front()->m_X[1] == 2 && read.GetPoints().back()->m_X[0] == 11 && read.GetPoints().back()->m_X[1] == 12;
}

void
TestTextPointValues()
{
  // The default PointDim names z, which the writers leave out in 2D.
  Check(RoundTrip2D<MetaBlob, BlobPnt>(), "Read 2D ASCII Blob");
  Check(RoundTrip2D<MetaLandmark, LandmarkPnt>(), "Read 2D ASCII Landmark");
  Check(RoundTrip2D<MetaSurface, SurfacePnt>(), "Read 2D ASCII Surface");
  Check(RoundTrip2D<MetaLine, LinePnt>(), "Read 2D ASCII Line");
  Check(RoundTrip2D<MetaTube, TubePnt>(), "Read 2D ASCII Tube");
  Check(RoundTrip2D<MetaDTITube, DTITubePnt>(), "Read 2D ASCII DTITube");

  MetaDTITube tubeWritten(2);
  tubeWritten.GetPoints().push_back(new DTITubePnt(2));
  MetaDTITube tube;
  Check(tubeWritten.Write("testMeta16_points.meta") && tube.Read("testMeta16_points.meta") && tube.GetPoints().back()->m_TensorMatrix[0] == 1 &&
          tube.GetPoints().back()->m_TensorMatrix[1] == 0,
        "Read 2D ASCII DTITube tensor");

  MetaTubeGraph graph(2);
  for (int p = 0; p < 2; ++p)
  {
    auto * point = new TubeGraphPnt(2);
    point->m_GraphNode = p + 1;
    point->m_T[3] = 5;
    graph.GetPoints().push_back(point);
  }
  MetaTubeGraph graphRead;
  Check(graph.Write("testMeta16_graph.meta") && graphRead.Read("testMeta16_graph.meta") && graphRead.GetPoints().size() == 2 &&
          graphRead.GetPoints().back()->m_GraphNode == 2 && graphRead.GetPoints().back()->m_T[3] == 5,
        "Read 2D ASCII TubeGraph");

  MetaContour contour(2);
  contour.Interpolation(MET_EXPLICIT_INTERPOLATION);
  for (int p = 0; p < 2; ++p)
  {
    auto * controlPoint = new ContourControlPnt(2);
    controlPoint->m_Id = static_cast<unsigned int>(p);
    controlPoint->m_X[1] = 7;
    contour.GetControlPoints().push_back(controlPoint);
    auto * interpolatedPoint = new ContourInterpolatedPnt(2);
    interpolatedPoint->m_Id = static_cast<unsigned int>(p);
    interpolatedPoint->m_X[1] = 8;
    contour.GetInterpolatedPoints().push_back(interpolatedPoint);
  }
  MetaContour contourRead;
  Check(contour.Write("testMeta16_points.meta") && contourRead.Read("testMeta16_points.meta") &&
          contourRead.GetControlPoints().size() == 2 && contourRead.GetControlPoints().back()->m_X[1] == 7 &&
          contourRead.GetInterpolatedPoints().size() == 2 && contourRead.GetInterpolatedPoints().back()->m_X[1] == 8,
        "Read 2D ASCII Contour");

  // The writers print these values, but operator>> cannot read them.
  MetaTube special(3);
  auto *   point = new TubePnt(3);
  point->m_Curvature = std::numeric_limits<float>::quiet_NaN();
  point->m_Levelness = -std::numeric_limits<float>::infinity();
  point->m_Alpha3 = 1e-40F;
  special.GetPoints().push_back(point);
  MetaTube specialRead;
  Check(special.Write("testMeta16_points.meta") && specialRead.Read("testMeta16_points.meta") &&
          specialRead.GetPoints().size() == 1 && std::isnan(specialRead.GetPoints().front()->m_Curvature) &&
          specialRead.GetPoints().front()->m_Levelness == -std::numeric_limits<float>::infinity() &&
          specialRead.GetPoints().front()->m_Alpha3 > 0,
        "Read NaN, infinity and tiny values");

  MetaBlob noNewline;
  Check(ReadText(noNewline, "ObjectType = Blob\nNDims = 2\nElementType = MET_FLOAT\nPointDim = x y z red green blue alpha\n"
                            "NPoints = 1\nPoints = \n1 2 3 4 5 6") &&
          noNewline.GetPoints().front()->m_X[1] == 2 && noNewline.GetPoints().front()->m_Color[3] == 6,
        "Read a 2D row without a final newline");

  MetaBlob commas2D;
  Check(ReadText(commas2D, "ObjectType = Blob\nNDims = 2\nElementType = MET_FLOAT\nPointDim = x y z red green blue alpha\n"
                           "NPoints = 2\nPoints = \n1,2,3,4,5,6\n7, -8, 9, 1, 2, 3\n") &&
          commas2D.GetPoints().size() == 2 && commas2D.GetPoints().back()->m_X[1] == -8,
        "Read comma-separated 2D rows");

  for (const char * const sign : { "+-5", "- 5", "-" })
  {
    MetaBlob badSign;
    Check(!ReadText(badSign, std::string("ObjectType = Blob\nNDims = 2\nElementType = MET_FLOAT\nPointDim = x y r g b a\n"
                                         "NPoints = 1\nPoints = \n1 2 3 4 5 ") + sign + '\n'),
          std::string("Reject the value ") + sign);
  }

  MetaContour nanId;
  Check(ReadText(nanId, "ObjectType = Contour\nNDims = 2\nClosed = 0\nControlPointDim = id x y xp yp v1 v2 r g b a\nNControlPoints = 1\n"
                        "ControlPoints = \nnan 2 3 4 5 6 7 8 9 10 11 \n") &&
          nanId.GetControlPoints().front()->m_Id == 0,
        "Read contour with an id that is not a number");

  MetaBlob commas;
  Check(ReadText(commas, "ObjectType = Blob\nNDims = 2\nElementType = MET_FLOAT\nPointDim = x y r g b a\nNPoints = 2\nPoints = \n"
                         "1,-2,1e-50,0,0,1\n3,4,0,0,0,.5") &&
          commas.GetPoints().size() == 2 && commas.GetPoints().front()->m_X[1] == -2 &&
          commas.GetPoints().back()->m_Color[3] == 0.5F,
        "Read comma-separated values without a final newline");
}

template <typename TObject>
void
CheckShortRows(const std::string & type, const std::string & names, int nValues)
{
  // The rows have as many columns as the writer stores, but the last names are for columns beyond them.
  TObject object;
  Check(!ReadText(object, "ObjectType = " + type + "\nNDims = 2\nElementType = MET_FLOAT\nPointDim = " + Repeat("unused ", 30) +
                            names + "\nNPoints = 1\nPoints = \n" + Repeat("7 ", nValues) + '\n'),
        "Reject " + type + " with names for missing columns");
}

struct CountingEvent : MetaEvent
{
  int  started = 0;
  int  stopped = 0;
  void StartReading(unsigned int) override { ++started; }
  void StopReading() override { ++stopped; }
};

template <typename TObject>
void
CheckEvents(const std::string & type, const std::string & name, const std::string & text)
{
  CountingEvent event;
  TObject       object;
  object.SetEvent(&event);
  Check(!ReadText(object, "ObjectType = " + type + "\nNDims = 2\n" + text) && event.started == 1 && event.stopped == 1,
        "Stop the event when " + name + " cannot be read");
}

void
TestFailedReads()
{
  CheckShortRows<MetaBlob>("Blob", "x y", 6);
  CheckShortRows<MetaLandmark>("Landmark", "x y", 6);
  CheckShortRows<MetaTubeGraph>("TubeGraph", "Node r p", 7);

  CheckEvents<MetaScene>("Scene", "Scene", "NObjects = 1\nObjectType = Blob\nNDims = 2\nElementType = MET_FLOAT\nPointDim = x y r g b a\n"
                                  "NPoints = 1\nPoints = \n1 2 3\n");
  for (const char * const binary : { "False", "True" })
  {
    const std::string start = std::string("BinaryData = ") + binary + "\nPointDim = ";
    const std::string points = "\nNPoints = 2\nPoints = \n1 2 3\n";
    const std::string suffix = std::string(", BinaryData = ") + binary;
    CheckEvents<MetaTube>("Tube", "Tube" + suffix, start + "x y r" + points);
    CheckEvents<MetaTubeGraph>("TubeGraph", "TubeGraph" + suffix, start + "Node r p" + points);
    CheckEvents<MetaDTITube>("Tube", "DTITube" + suffix, start + "x y tensor1 tensor2 tensor3 tensor4 tensor5 tensor6" + points);
  }
  CheckEvents<MetaDTITube>("Tube", "DTITube without y", "PointDim = x a b c d e f g\nNPoints = 1\nPoints = \n1 2 3 4 5 6 7 8 \n");
}

void
TestTruncatedScenes()
{
  const std::string blob = "ObjectType = Blob\nNDims = 2\nElementType = MET_FLOAT\nPointDim = x y r g b a\nNPoints = 1\nPoints = \n";
  const std::string scene = "ObjectType = Scene\nNDims = 2\nNObjects = ";
  MetaScene         complete;
  Check(ReadText(complete, scene + "2\n" + blob + "1 2 3 4 5 6 \n" + blob + "1 2 3 4 5 6 \n") &&
          complete.GetObjectList()->size() == 2,
        "Read complete scene");
  MetaScene truncated;
  Check(!ReadText(truncated, scene + "2\n" + blob + "1 2 3 4 5 6 \n" + blob + "1 2 3 4 5\n"), "Reject truncated scene");
  MetaScene missing;
  Check(!ReadText(missing, scene + "2000000000\n" + blob + "1 2 3 4 5 6 \n"), "Reject scene with missing objects");
  MetaScene unknown;
  Check(!ReadText(unknown, scene + "3\n" + blob + "1 2 3 4 5 6 \nObjectType = Unknown\nNDims = 2\n" + blob + "1 2 3 4 5 6 \n") &&
          unknown.GetObjectList()->size() == 1,
        "Reject scene with an unknown object type");

  const std::string fem = "1\nObjectType = FEMObject\nNDims = 2\nElementDataFile = LOCAL\n";
  const std::string node = "<Node>\n0\n2 3 4\n";
  MetaScene         withoutLastEnd;
  Check(ReadText(withoutLastEnd, scene + fem + node + "<END>\n<END>\n<END>\n") && withoutLastEnd.GetObjectList()->size() == 1,
        "Read FEM object without the last <END>");
  const std::string sections = node + "<END>\n<END>\n<END>\n";
  for (const char * const load : { "<LoadEdge>\n0\n0\n0\n1\n2\n5 6\n", "<LoadNode>\n0\n0\n0\n2 5 6", "<LoadBC>\n0\n0\n0\n1 5\n" })
  {
    MetaScene endsWithLoad;
    Check(ReadText(endsWithLoad, scene + fem + sections + load), std::string("Read FEM object that ends with ") + load);
  }
  for (const char * const cut : { "<Node>\n", "<Node>\n1\n", "<Node>\n1\n2 3", "<Node" })
  {
    MetaScene truncatedNode;
    Check(!ReadText(truncatedNode, scene + fem + node + cut), std::string("Reject FEM object that ends with ") + cut);
  }

  // Contours without interpolated points are followed directly by the next object.
  MetaScene written(2);
  for (int i = 0; i < 3; ++i)
  {
    auto * contour = new MetaContour(2);
    contour->Interpolation(i == 1 ? MET_EXPLICIT_INTERPOLATION : MET_NO_INTERPOLATION);
    contour->ID(i + 1);
    contour->GetControlPoints().push_back(new ContourControlPnt(2));
    written.AddObject(contour);
  }
  MetaScene              read;
  std::ostringstream     errors;
  std::streambuf * const errorBuffer = std::cerr.rdbuf(errors.rdbuf());
  const bool             contoursRead = written.Write("testMeta16_text.meta") && read.Read("testMeta16_text.meta");
  std::cerr.rdbuf(errorBuffer);
  Check(contoursRead && read.GetObjectList()->size() == 3 && read.GetObjectList()->back()->ID() == 3,
        "Read scene of contours without interpolated points");
  Check(errors.str().empty(), "No errors for contours without interpolated points");
}

// Read a scene in which other objects follow this one. The scene deletes the object.
MetaObject *
CheckInScene(MetaScene & read, const std::string & name, MetaObject * object)
{
  MetaScene written(2);
  written.AddObject(object);
  for (int i = 0; i < 2; ++i)
  {
    auto * ellipse = new MetaEllipse(2);
    ellipse->Radius(3);
    written.AddObject(ellipse);
  }
  const bool complete =
    written.Write("testMeta16_text.meta") && read.Read("testMeta16_text.meta") && read.GetObjectList()->size() == 3;
  Check(complete, "Read objects after " + name);
  return complete ? read.GetObjectList()->front() : nullptr;
}

void
TestObjectsInScenes()
{
  {
    MetaScene scene;
    auto * gaussian = new MetaGaussian(2);
    gaussian->Sigma(4);
    const auto * const gaussianRead = dynamic_cast<MetaGaussian *>(CheckInScene(scene, "Gaussian", gaussian));
    Check(gaussianRead != nullptr && gaussianRead->Sigma() == 4 && !strcmp(gaussianRead->ObjectTypeName(), "Gaussian"),
          "Read Gaussian from a scene");
  }
  for (const char * const newline : { "\n", "\r\n" })
  {
    // Sigma is not the last field.
    const std::string end = newline;
    const std::string gaussian = "ObjectType = Gaussian" + end + "NDims = 2" + end + "Sigma = 4" + end + "Maximum = 2" + end +
                                 "Radius = 3" + end + "ID = 7" + end;
    MetaGaussian      single;
    Check(ReadText(single, gaussian) && single.Sigma() == 4 && single.Radius() == 3 && single.ID() == 7,
          "Read Gaussian with Sigma before other fields");
    MetaScene scene;
    Check(ReadText(scene, "ObjectType = Scene" + end + "NDims = 2" + end + "NObjects = 3" + end + gaussian + gaussian +
                            "ObjectType = Ellipse" + end + "NDims = 2" + end + "Radius = 5 6" + end) &&
            scene.GetObjectList()->size() == 3 && scene.GetObjectList()->front()->ID() == 7 &&
            dynamic_cast<MetaGaussian *>(*std::next(scene.GetObjectList()->begin()))->Radius() == 3 &&
            dynamic_cast<MetaEllipse *>(scene.GetObjectList()->back())->Radius()[1] == 6,
          "Read scene with Sigma before other fields");
  }
  {
    MetaGaussian untyped;
    Check(ReadText(untyped, "NDims = 2\nMaximum = 2\nRadius = 3\nSigma = 4\nOther = 5\n") && untyped.Sigma() == 4 &&
            untyped.GetNumberOfAdditionalReadFields() == 1,
          "Read Gaussian without ObjectType");
  }
  {
    MetaScene scene;
    CheckInScene(scene, "TubeGraph without points", new MetaTubeGraph(2));
  }
  {
    // The data file is next to the scene, not in the current directory.
    MakeDirectory("testMeta16_scene");
    auto * image = NewRampImage();
    image->ElementDataFileName("image.raw");
    MetaScene written(3);
    written.BinaryData(true);
    written.AddObject(image);
    written.AddObject(new MetaEllipse(3));
    MetaScene  read;
    const bool complete = written.Write("testMeta16_scene/scene.scn") && read.Read("testMeta16_scene/scene.scn") &&
                          read.GetObjectList()->size() == 2;
    Check(complete && dynamic_cast<MetaImage *>(read.GetObjectList()->front())->ElementData(23) == image->ElementData(23),
          "Read scene in another directory with an image in a separate file");
  }
  for (const char * const count : { "-1", "4000000000" })
  {
    MetaScene scene;
    Check(!ReadText(scene, std::string("ObjectType = Scene\nNDims = 2\nNObjects = ") + count + '\n'),
          std::string("Reject scene with NObjects = ") + count);
  }
  {
    const std::string dtiTube = "ObjectType = DTITube\nNDims = 3\nPointDim = x y z tensor1 tensor2 tensor3 tensor4 tensor5 tensor6\n"
                                "NPoints = 0\nPoints = \n";
    const std::string mesh = "ObjectType = Mesh\nNDims = 3\nPointType = MET_FLOAT\nPointDataType = MET_FLOAT\n"
                             "CellDataType = MET_FLOAT\nNCellTypes = 1\nPointDim = ID x y z\nNPoints = 0\nPoints = \n"
                             "CellType = VTX\nNCells = 0\nCells = \nNCellLinks = 1\nCellLinks = \n0 1 0\n";
    MetaScene         scene;
    Check(ReadText(scene, "ObjectType = Scene\nNDims = 3\nNObjects = 3\n" + dtiTube + mesh + "ObjectType = Ellipse\nNDims = 3\nRadius = 5 6 7\n") &&
            scene.GetObjectList()->size() == 3 &&
            dynamic_cast<MetaMesh *>(*std::next(scene.GetObjectList()->begin()))->GetCellLinks().size() == 1,
          "Read DTI tube and mesh without points from a scene");
  }
  {
    const std::string header = "ObjectType = Contour\nNDims = 2\nClosed = 0\nControlPointDim = id x y xp yp v1 v2 r g b a\n"
                               "NControlPoints = 2\nControlPoints = \n";
    MetaContour       contour;
    Check(ReadText(contour, header + "4294967295 2 3 4 5 6 7 8 9 10 11 \nnan 2 3 4 5 6 7 8 9 10 11 \n") &&
            contour.GetControlPoints().front()->m_Id == 4294967295U && contour.GetControlPoints().back()->m_Id == 0,
          "Read contour with the largest id and a nan id");
    MetaTubeGraph graph;
    Check(ReadText(graph, "ObjectType = TubeGraph\nNDims = 3\nPointDim = Node r p\nNPoints = 3\nPoints = \nnan 1 2 \n1e20 1 2 \n-1 1 2 \n") &&
            graph.GetPoints()[0]->m_GraphNode == 0 && graph.GetPoints()[1]->m_GraphNode == std::numeric_limits<int>::max() &&
            graph.GetPoints()[2]->m_GraphNode == -1,
          "Read tube graph with nan, large, and negative ids");
  }
  {
    MetaScene scene;
    CheckInScene(scene, "Blob without points", new MetaBlob(2));
  }
  {
    MetaScene scene;
    CheckInScene(scene, "Landmark without points", new MetaLandmark(2));
  }
  {
    MetaScene scene;
    CheckInScene(scene, "Line without points", new MetaLine(2));
  }
  {
    MetaScene scene;
    CheckInScene(scene, "Surface without points", new MetaSurface(2));
  }
  {
    MetaScene scene;
    CheckInScene(scene, "Contour without points", new MetaContour(2));
  }
  {
    auto * graph = new MetaTubeGraph(2);
    graph->GetPoints().push_back(new TubeGraphPnt(2));
    MetaScene scene;
    Check(dynamic_cast<MetaTubeGraph *>(CheckInScene(scene, "TubeGraph", graph)) != nullptr, "Read TubeGraph from a scene");
  }
  {
    // Rows that end without a space after the last value.
    const std::string blob = "ObjectType = Blob\nNDims = 2\nElementType = MET_FLOAT\nPointDim = x y r g b a\nNPoints = 2\nPoints = \n"
                             "1 2 3 4 5 6\n7 8 9 1 2 3\n";
    const std::string mesh = "ObjectType = Mesh\nNDims = 3\nPointType = MET_FLOAT\nPointDataType = MET_FLOAT\n"
                             "CellDataType = MET_FLOAT\nNCellTypes = 1\nPointDim = ID x y z\nNPoints = 1\nPoints = \n0 1 2 3\n"
                             "CellType = VTX\nNCells = 1\nCells = \n0 0\nNCellLinks = 1\nCellLinks = \n0 1 0\n";
    MetaScene         scene;
    Check(ReadText(scene, "ObjectType = Scene\nNDims = 3\nNObjects = 4\n" + blob + mesh + blob + blob) &&
            scene.GetObjectList()->size() == 4 &&
            dynamic_cast<MetaMesh *>(*std::next(scene.GetObjectList()->begin()))->GetCellLinks().size() == 1,
          "Read scene with rows that do not end with a space");
  }
  {
    const std::string comments = "Comment = 1\nComment = 2\nComment = 3\nComment = 4\n";
    const std::string contour = "ObjectType = Contour\nNDims = 2\nClosed = 0\nControlPointDim = id x y xp yp v1 v2 r g b a\nNControlPoints = 1\n"
                                "ControlPoints = \n1 2 3 4 5 6 7 8 9 10 11 \n";
    MetaScene         scene;
    const bool        complete = ReadText(scene, "ObjectType = Scene\nNDims = 2\nNObjects = 2\n" + contour + "Comment = 1\n" + contour + comments +
                                            "Interpolation = MET_EXPLICIT\n" + comments +
                                            "InterpolatedPointDim = id x y r g b a\nNInterpolatedPoints = 1\nInterpolatedPoints = \n1 2 3 4 5 6 7 \n");
    Check(complete && scene.GetObjectList()->size() == 2 &&
            dynamic_cast<MetaContour *>(scene.GetObjectList()->front())->GetInterpolatedPoints().empty() &&
            dynamic_cast<MetaContour *>(scene.GetObjectList()->back())->Interpolation() == MET_EXPLICIT_INTERPOLATION &&
            dynamic_cast<MetaContour *>(scene.GetObjectList()->back())->GetInterpolatedPoints().size() == 1,
          "Read contours with comments before the interpolated points");
  }
  for (const MET_InterpolationEnumType type :
       { MET_NO_INTERPOLATION, MET_EXPLICIT_INTERPOLATION, MET_BEZIER_INTERPOLATION, MET_LINEAR_INTERPOLATION })
  {
    auto * contour = new MetaContour(2);
    contour->Interpolation(type);
    contour->GetControlPoints().push_back(new ContourControlPnt(2));
    contour->GetInterpolatedPoints().push_back(new ContourInterpolatedPnt(2));
    const std::string name = "Contour with interpolation " + std::to_string(type);
    MetaScene         scene;
    auto * const      contourRead = dynamic_cast<MetaContour *>(CheckInScene(scene, name, contour));
    Check(contourRead != nullptr && contourRead->Interpolation() == type && contourRead->GetInterpolatedPoints().size() == 1,
          "Read interpolated points of " + name);
  }
}

void
TestSlicesInROI()
{
  // Slice number s holds the digit s.
  for (int s = 1; s <= 9; ++s)
  {
    std::ofstream("testMeta16_step" + std::to_string(s) + ".raw", std::ios::binary) << std::string(12, static_cast<char>('0' + s));
  }
  const std::string header = "ObjectType = Image\nNDims = 3\nDimSize = 4 3 5\nElementType = MET_UCHAR\nElementDataFile = ";
  const char * const fileName = "testMeta16_text.meta";
  int                indexMin[3] = { 0, 0, 1 };
  int                indexMax[3] = { 3, 2, 2 };
  std::ofstream(fileName, std::ios::binary) << header << "testMeta16_step%d.raw 1 9 2\n";
  MetaImage stepped;
  Check(stepped.ReadROI(indexMin, indexMax, fileName) && stepped.ElementData(1) == '3' && stepped.ElementData(12) == '5',
        "Read ROI with a slice step");

  std::string list = header + "LIST\n";
  for (int s = 1; s <= 3; ++s)
  {
    list += "testMeta16_step" + std::to_string(s) + ".raw\n";
  }
  std::ofstream(fileName, std::ios::binary) << list;
  MetaImage listed;
  Check(listed.ReadROI(indexMin, indexMax, fileName) && listed.ElementData(1) == '2' && listed.ElementData(12) == '3',
        "Read ROI from a LIST");
  // The last name does not need a newline.
  std::ofstream(fileName, std::ios::binary) << "ObjectType = Image\nNDims = 3\nDimSize = 4 3 2\nElementType = MET_UCHAR\n"
                                               "ElementDataFile = LIST\ntestMeta16_step1.raw\ntestMeta16_step2.raw";
  int       endMin[3] = { 0, 0, 0 };
  int       endMax[3] = { 3, 2, 1 };
  MetaImage listEnd;
  Check(listEnd.ReadROI(endMin, endMax, fileName) && listEnd.ElementData(23) == '2', "Read ROI from a LIST without a final newline");
  MetaImage listEndRead;
  Check(listEndRead.Read(fileName) && listEndRead.ElementData(23) == '2', "Read a LIST without a final newline");
  std::ofstream(fileName, std::ios::binary) << list;
  indexMax[2] = 3;
  MetaImage shortList;
  Check(!shortList.ReadROI(indexMin, indexMax, fileName), "Reject ROI beyond the end of a LIST");
}

void
TestTextImageROI()
{
  // Pixel (x, y) has the channels 10 * y + x and 100 + 10 * y + x.
  std::string text = "ObjectType = Image\nNDims = 2\nBinaryData = False\nDimSize = 4 4\nElementNumberOfChannels = 2\n"
                     "ElementType = MET_DOUBLE\nElementDataFile = LOCAL\n";
  for (int y = 0; y < 4; ++y)
  {
    for (int x = 0; x < 4; ++x)
    {
      text += std::to_string(10 * y + x) + ' ' + std::to_string(100 + 10 * y + x) + ' ';
    }
  }
  const std::string complete = text;
  std::ofstream("testMeta16_text.meta", std::ios::binary) << complete;

  const char * const fileName = "testMeta16_text.meta";
  int                partMin[2] = { 1, 2 };
  int                partMax[2] = { 2, 3 };
  double             part[8] = {};
  MetaImage          partRead;
  Check(partRead.ReadROI(partMin, partMax, fileName, true, part) && part[0] == 21 && part[1] == 121 && part[2] == 22 &&
          part[7] == 132,
        "Read ASCII ROI");

  int       sampledMin[2] = { 0, 0 };
  int       sampledMax[2] = { 1, 1 };
  double    sampled[8] = {};
  MetaImage sampledRead;
  Check(sampledRead.ReadROI(sampledMin, sampledMax, fileName, true, sampled, 2) && sampled[2] == 2 && sampled[4] == 20 &&
          sampled[7] == 122,
        "Read subsampled ASCII ROI");

  // More values than pixels must not be written past the buffer.
  MetaImage extraWhole; // ReadROI does not free the data of an earlier Read
  MetaImage extra;
  int       wholeMin[2] = { 0, 0 };
  int       wholeMax[2] = { 3, 3 };
  Check(ReadText(extraWhole, complete + Repeat("7 ", 500)) && extra.ReadROI(wholeMin, wholeMax, fileName) && extra.ElementData(31) == 133,
        "Read ASCII ROI with extra values");

  // The last value, 133, is cut off.
  std::ofstream(fileName, std::ios::binary) << complete.substr(0, complete.size() - 2);
  MetaImage cut;
  Check(!cut.ReadROI(wholeMin, wholeMax, fileName), "Reject ROI of ASCII image that ends inside a value");
  std::ofstream(fileName, std::ios::binary) << complete;
  int       reversedMin[2] = { 2, 0 };
  int       reversedMax[2] = { 1, 3 };
  MetaImage reversed;
  Check(!reversed.ReadROI(reversedMin, reversedMax, fileName), "Reject ROI that ends before it starts");

  int       outsideMax[2] = { 4, 3 };
  MetaImage outside;
  Check(!outside.ReadROI(wholeMin, outsideMax, fileName), "Reject ROI outside the ASCII image");
  int       negativeMin[2] = { -1, 0 };
  MetaImage negative;
  Check(!negative.ReadROI(negativeMin, wholeMax, fileName), "Reject ROI with a negative index");
  int       unsampledMin[2] = { 0, 0 };
  int       unsampledMax[2] = { 3, 3 };
  MetaImage unsampled;
  Check(!unsampled.ReadROI(unsampledMin, unsampledMax, fileName, true, nullptr, 0), "Reject a subsampling factor of 0");
  MetaImage sampledOutside;
  Check(!sampledOutside.ReadROI(wholeMin, wholeMax, fileName, true, nullptr, 2), "Reject subsampled ROI outside the image");

  const std::string header = "ObjectType = Image\nElementType = MET_UCHAR\n";
  std::ofstream(fileName, std::ios::binary) << header << "NDims = 2\nBinaryData = False\nDimSize = 0 0\nElementDataFile = LOCAL\n1 2\n";
  MetaImage empty;
  Check(!empty.ReadROI(wholeMin, wholeMax, fileName), "Reject ROI of an empty ASCII image");

  std::ofstream(fileName, std::ios::binary) << header << "NDims = 2\nBinaryData = True\nDimSize = 4 4\nElementDataFile = LOCAL\n123";
  // ReadROI scales the indices it is given, so sampledMax cannot be used again.
  int       truncatedMin[2] = { 0, 0 };
  int       truncatedMax[2] = { 1, 1 };
  MetaImage sampledTruncated;
  Check(!sampledTruncated.ReadROI(truncatedMin, truncatedMax, fileName, true, nullptr, 2),
        "Reject subsampled ROI of truncated binary image");

  for (const char * const data : { "LOCAL\n0123456789abcdef", "testMeta16_step%d.raw 1 7 2\n", "LIST\ntestMeta16_step1.raw\n" })
  {
    std::ofstream(fileName, std::ios::binary) << header << "NDims = 3\nBinaryData = True\nDimSize = 2 2 1\nElementDataFile = " << data;
    int       largeMin[3] = { 0, 0, 0 };
    int       largeMax[3] = { 1, 1, 3 };
    MetaImage large;
    Check(!large.ReadROI(largeMin, largeMax, fileName), std::string("Reject ROI larger than the image: ") + data);
  }
}

void
TestImageValues()
{
  const std::string image = "ObjectType = Image\nNDims = 1\nDimSize = 2\nElementType = ";
  const std::string local = "\nBinaryData = False\nElementDataFile = LOCAL\n";
  int               indexMin[1] = { 0 };
  int               indexMax[1] = { 1 };
  for (const char * const value : { "nan", "-inf" })
  {
    const std::string values = local + "1 " + value + " \n";
    MetaImage         integerImage;
    MetaImage         integerROI;
    Check(!ReadText(integerImage, image + "MET_SHORT" + values) && !integerROI.ReadROI(indexMin, indexMax, "testMeta16_text.meta"),
          std::string("Reject integer image with ") + value);
    MetaImage floatImage;
    MetaImage floatROI;
    Check(ReadText(floatImage, image + "MET_FLOAT" + values) && !std::isfinite(floatImage.ElementData(1)) &&
            floatROI.ReadROI(indexMin, indexMax, "testMeta16_text.meta") && !std::isfinite(floatROI.ElementData(1)),
          std::string("Read image with ") + value);
  }

  // A value too small to be normalized is read, but must not stand in for a missing one.
  MetaImage tiny;
  Check(ReadText(tiny, image + "MET_DOUBLE" + local + "1 1e-310 \n") && tiny.ElementData(1) > 0, "Read image with a tiny value");
  MetaImage truncated;
  Check(!ReadText(truncated, image + "MET_DOUBLE" + local + "1e-310\n"), "Reject truncated ASCII image");
  for (const char * const sign : { "+-5", "- 5", "-" })
  {
    MetaImage badSign;
    Check(!ReadText(badSign, image + "MET_SHORT" + local + "1 " + sign + " \n"), std::string("Reject the value ") + sign);
  }

  for (const char * const type : { "MET_STRING", "MET_NONE", "MET_OTHER", "MET_UNKNOWN" })
  {
    MetaImage typedImage;
    Check(!ReadText(typedImage, image + type + local + "123456789 123456789 \n"), std::string("Reject image of ") + type);
    MetaImage typedHeader;
    Check(typedHeader.Read("testMeta16_text.meta", false) && typedHeader.DimSize(0) == 2, std::string("Read header of image of ") + type);
    MetaImage typedROI;
    Check(!typedROI.ReadROI(indexMin, indexMax, "testMeta16_text.meta"), std::string("Reject ROI of ") + type);
  }
}

void
RemoveFiles()
{
  const std::string directory = "testMeta16_2%concentration";
  for (const char * const name : { "single.mhd", "single.raw", "single.zraw", "sliced.mhd", "slice001.raw", "slice002.raw",
                                   "slice001.zraw", "slice002.zraw" })
  {
    std::remove((directory + '/' + name).c_str());
  }
#if defined(_WIN32)
  _rmdir(directory.c_str());
#else
  rmdir(directory.c_str());
#endif
  std::remove("testMeta16_scene/scene.scn");
  std::remove("testMeta16_scene/image.raw");
#if defined(_WIN32)
  _rmdir("testMeta16_scene");
#else
  rmdir("testMeta16_scene");
#endif
  for (int s = 1; s <= 9; ++s)
  {
    std::remove(("testMeta16_step" + std::to_string(s) + ".raw").c_str());
  }
  for (const char * const name :
       { "utf8.mha", "malformed.mha", "slices.mhd", "slice001.raw", "slice002.raw", "slicerange.mhd", "far.mhd", "far0.raw",
         "far2000000000.raw", "far-294967296.raw", "longstrings.mha", "longform.meta", "longpointdim.tre", "longkey.mha", "shortcompressed.mha",
         "text.meta", "points.meta", "tube.meta", "graph.meta", "transform.tfm", "array.mva" })
  {
    std::remove((std::string("testMeta16_") + name).c_str());
  }
}

} // namespace

int
main(int, char *[])
{
  TestUtf8FieldValues();
  TestPercentInDirectory();
  TestMalformedHeaders();
  TestLongStringFields();
  TestLongDTIPointDim();
  TestLongUnknownKey();
  TestPointDimColumns();
  TestFixedSizeMembers();
  TestPointElementTypes();
  TestNewPointsAreZero();
  TestMeshAndContourCounts();
  TestImpossibleImageSizes();
  TestSliceRanges();
  TestShortCompressedData();
  TestTransformParameters();
  TestTruncatedText();
  TestArrays();
  TestTextPointValues();
  TestFailedReads();
  TestTruncatedScenes();
  TestObjectsInScenes();
  TestSlicesInROI();
  TestTextImageROI();
  TestImageValues();
  RemoveFiles();
  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
